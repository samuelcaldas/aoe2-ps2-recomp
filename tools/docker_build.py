#!/usr/bin/env python3
"""Build the recompiled game for one platform inside its Docker image.

Every platform builds in a container on the `docker-dev` context, with the
repository mounted at /src and outputs under the ignored build/docker-<platform>/.
The container is capped in memory (no swap) and CPUs so the generated code
cannot exhaust the host. Images run as the host user, so build outputs stay
owned by that user. Safe to re-run: image builds are cached and CMake/Ninja
resume incrementally.

Exit codes: 0 success, 2 preflight failed, otherwise the failing docker exit code.
"""
from __future__ import annotations

import argparse
from dataclasses import replace
import os
import shlex
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT))

from tools import extract_disc

CONTAINER_ROOT = "/src"
DOCKER_CONTEXT = "docker-dev"
GENERATED_DIR = REPO_ROOT / "generated" / "SLES-50282"
MEMORY_LIMIT = os.environ.get("AOE2_BUILD_MEMORY", "12g")
EXIT_PREFLIGHT = 2
DEFAULT_JOBS = 8
DEFAULT_ANDROID_ABIS = "arm64-v8a,x86_64"

PLATFORM_ALIASES = {
    "pc": "desktop",
}


class PreflightError(RuntimeError):
    """Raised when a prerequisite for a containerized build is missing."""


@dataclass(frozen=True)
class PlatformSpec:
    """How one platform is built inside its image.

    `commands` are shell lines run in order inside the container; `{jobs}` and
    `{build_dir}` (absolute, inside the container) are substituted.
    """

    dockerfile: str
    image: str
    build_dir: str
    commands: tuple
    devices: tuple = ()
    test_commands: tuple = ()


def cmake_commands(*configure_args: str, targets: tuple = ("aoe2_game",)) -> tuple:
    configure = shlex.join(["cmake", "-S", CONTAINER_ROOT, "-B", "{build_dir}", "-G", "Ninja",
                            "-DPS2X_ENABLE_FUNCTION_LOG_TRACKER=OFF", *configure_args])
    build = shlex.join(["cmake", "--build", "{build_dir}", "--target", *targets, "-v"]) + " -j {jobs}"
    return (configure, build)


def hd_stage_command(platform: str) -> str:
    """Stage imported HD assets when explicitly enabled and a local catalog exists."""
    return (
        "if [ -f game/hd-edition/catalog.json ]; then "
        f"python3 tools/stage_hd_assets.py --platform {platform} && "
        f"python3 tools/verify_hd_stage.py --platform {platform}; "
        "else printf '%s\\n' 'HD assets not imported; skipping staging'; fi"
    )


def with_hd_stage(platform: str, commands: tuple) -> tuple:
    return (hd_stage_command(platform), *commands)


def desktop_commands(*extra_configure: str) -> tuple:
    return cmake_commands(
        "-DCMAKE_BUILD_TYPE=Debug", "-DAOE2_BUILD_GAME=ON", "-DAOE2_BUILD_DESKTOP_PROBE=ON", *extra_configure,
        targets=("aoe2_game", "desktop_runtime_probe", "aoe2_input_tests"),
    )


# Diagnostic variants build into their own directory so the normal artifacts stay untouched.
DIAGNOSTIC_VARIANTS = {
    "desktop": PlatformSpec(
        dockerfile="docker/desktop/Dockerfile",
        image="aoe2-build-desktop",
        build_dir="build/docker-desktop-diagnostics",
        commands=desktop_commands("-DAOE2_RUNTIME_DIAGNOSTICS=ON"),
        test_commands=("ctest --test-dir {build_dir} --output-on-failure -V -R 'desktop_runtime_probe_init|input_tests'",),
    ),
}

PLATFORMS = {
    "desktop": PlatformSpec(
        dockerfile="docker/desktop/Dockerfile",
        image="aoe2-build-desktop",
        build_dir="build/docker-desktop",
        commands=desktop_commands(),
        test_commands=("ctest --test-dir {build_dir} --output-on-failure -V -R 'desktop_runtime_probe_init|input_tests'",),
    ),
    "android": PlatformSpec(
        dockerfile="docker/android/Dockerfile",
        image="aoe2-build-android",
        build_dir="build/docker-android",
        commands=(
            "export GRADLE_USER_HOME={build_dir}/gradle-home",
            "cd platform/android && gradle --build-cache --no-daemon --console=plain assembleDebug "
            "-Paoe2NativeJobs={jobs} -Paoe2Abis=arm64-v8a,x86_64",
            "mkdir -p {build_dir} && cp app/build/outputs/apk/debug/app-debug.apk {build_dir}/aoe2-recomp-debug.apk",
        ),
        test_commands=(
            "cd platform/android && gradle --build-cache --no-daemon --console=plain testDebugUnitTest",
        ),
    ),
    "switch": PlatformSpec(
        dockerfile="docker/switch/Dockerfile",
        image="aoe2-build-switch",
        build_dir="build/docker-switch",
        commands=cmake_commands(
            "-DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake", "-DCMAKE_BUILD_TYPE=Debug",
            "-DAOE2_RUNTIME_DIAGNOSTICS=ON",
            "-DAOE2_BUILD_GAME=ON", "-DAOE2_DEFAULT_BOOT_ELF=AOK.ELF",
            "-DPLATFORM=SDL", "-DPS2X_ENABLE_FFMPEG=OFF",
            targets=("aoe2_game_nro",),
        ),
        test_commands=(
            "printf '%s\\n' 'Switch NRO tests run in emulator container; run python3 tools/validate_switch.py'",
        ),
    ),
}


def canonical_platform_name(platform: str) -> str:
    return PLATFORM_ALIASES.get(platform, platform)


def container_name_for(args: argparse.Namespace) -> str:
    """Distinct container identifier per platform/variant so parallel runs do not collide."""
    platform = canonical_platform_name(args.platform)
    build_type = getattr(args, "build_type", "Debug").lower()
    suffix = "" if build_type == "debug" else f"-{build_type}"
    if getattr(args, "diagnostics", False):
        suffix += "-diagnostics"
    return f"aoe2-build-{platform}{suffix}"


def ensure_container_clean(name: str) -> None:
    """Ensure no stale stopped container with `name` blocks docker run --name."""
    inspect = subprocess.run(
        ["docker", "--context", DOCKER_CONTEXT, "container", "inspect", "-f", "{{.State.Running}}", name],
        capture_output=True,
        text=True,
    )
    if inspect.returncode == 0:
        if inspect.stdout.strip() == "false":
            subprocess.run(
                ["docker", "--context", DOCKER_CONTEXT, "rm", "-f", name],
                capture_output=True,
            )
        else:
            raise PreflightError(f"container '{name}' is already running")


def generated_source_count() -> int:
    return sum(1 for _ in GENERATED_DIR.glob("*.cpp")) if GENERATED_DIR.is_dir() else 0


def ensure_disc_extracted(args: argparse.Namespace) -> None:
    """Extract the owned ISO into the CD root when missing or stale (skipped for --dry-run)."""
    if getattr(args, "dry_run", False) or getattr(args, "skip_extract", False):
        return
    try:
        status = extract_disc.ensure_extracted(REPO_ROOT / "game" / "SLES-50282")
    except extract_disc.DiscExtractError as error:
        raise PreflightError(str(error)) from error
    print(f"[disc] {status}", flush=True)


def ensure_app_icon(args: argparse.Namespace) -> None:
    """Best-effort: derive the Switch and Android icon from the owned game; warn and keep the default icon on failure."""
    if getattr(args, "dry_run", False) or getattr(args, "skip_extract", False):
        return
    if canonical_platform_name(args.platform) not in ("switch", "android"):
        return
    result = subprocess.run([sys.executable, str(REPO_ROOT / "tools" / "extract_nro_icon.py")],
                            capture_output=True, text=True)
    if result.returncode != 0:
        sys.stderr.write(f"Warning: application icon not derived; the build keeps the default icon. {result.stderr.strip()}\n")
    else:
        print(result.stdout.strip(), flush=True)


def check_graphics_options(platform: str, expanded_viewport: bool, native_graphics: bool) -> None:
    if expanded_viewport and platform != "switch":
        raise PreflightError("--experimental-expanded-viewport is available only for Switch")
    if native_graphics and platform not in ("desktop", "switch"):
        raise PreflightError("--experimental-native-graphics is available only for desktop and Switch")


def check_preflight(args: argparse.Namespace) -> None:
    """Fail fast before any heavy work; raises PreflightError."""
    if shutil.which("docker") is None:
        raise PreflightError("docker CLI not found")
    if generated_source_count() == 0:
        raise PreflightError(f"no generated sources in {GENERATED_DIR}; run tools/run_ps2recomp_pipeline.py")
    contexts = subprocess.run(["docker", "context", "ls", "--format", "{{.Name}}"], capture_output=True, text=True)
    if DOCKER_CONTEXT not in contexts.stdout.split():
        raise PreflightError(f"docker context '{DOCKER_CONTEXT}' not found")
    if args.jobs < 1:
        raise PreflightError("--jobs must be at least 1")
    ensure_disc_extracted(args)
    ensure_app_icon(args)
    check_graphics_options(canonical_platform_name(args.platform), args.experimental_expanded_viewport,
                           args.experimental_native_graphics)
    if args.switch_deko3d and canonical_platform_name(args.platform) != "switch":
        raise PreflightError("experimental graphics options are available only for Switch")
    if not getattr(args, "dry_run", False):
        ensure_container_clean(container_name_for(args))


def select_spec(platform: str, diagnostics: bool, build_type: str | None = None, enable_hd_assets: bool = False) -> PlatformSpec:
    """Return the build spec for a platform, or its diagnostic variant; raises PreflightError if none exists."""
    canonical = canonical_platform_name(platform)
    if diagnostics and canonical not in DIAGNOSTIC_VARIANTS:
        raise PreflightError(f"--diagnostics is only available for: {', '.join(sorted(DIAGNOSTIC_VARIANTS))}")
    base = DIAGNOSTIC_VARIANTS[canonical] if diagnostics else PLATFORMS[canonical]
    build_type = build_type or ("Debug" if diagnostics else "Release")
    build_type_name = build_type.lower()
    if canonical == "android" and build_type_name not in ("debug", "release"):
        raise PreflightError("Android supports only Debug and Release builds")
    suffix = "" if build_type_name == "debug" else f"-{build_type_name}"
    if diagnostics:
        suffix += "-diagnostics"
    build_dir = f"build/docker-{canonical}{suffix}"
    commands = list(base.commands)
    test_commands = base.test_commands
    if canonical == "android":
        variant = "Release" if build_type_name == "release" else "Debug"
        commands = [
            command.replace("assembleDebug", f"assemble{variant}")
            .replace("/apk/debug/app-debug.apk", f"/apk/{build_type_name}/app-{build_type_name}.apk")
            .replace("aoe2-recomp-debug.apk", f"aoe2-recomp-{build_type_name}.apk")
            for command in commands
        ]
        # Also maintain a backward-compatible copy in build/docker-android/ for existing tooling
        commands.append(
            f"if [ '{{build_dir}}' != '{CONTAINER_ROOT}/build/docker-android' ]; then "
            f"mkdir -p {CONTAINER_ROOT}/build/docker-android && "
            f"cp {{build_dir}}/aoe2-recomp-{build_type_name}.apk {CONTAINER_ROOT}/build/docker-android/aoe2-recomp-{build_type_name}.apk; fi"
        )
        test_commands = tuple(command.replace("testDebugUnitTest", f"test{variant}UnitTest")
                              for command in test_commands)
    if canonical in ("desktop", "switch"):
        for index, command in enumerate(commands):
            if command.startswith("cmake -S "):
                command = command.replace("-DCMAKE_BUILD_TYPE=Debug", f"-DCMAKE_BUILD_TYPE={build_type}")
                command = command.replace("-DAOE2_RUNTIME_DIAGNOSTICS=ON", "-DAOE2_RUNTIME_DIAGNOSTICS=OFF")
                if build_type_name == "release":
                    command += " " + shlex.join((
                        "-DCMAKE_C_FLAGS_RELEASE=-O2 -DNDEBUG -g0",
                        "-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG -g0",
                    ))
                if diagnostics:
                    command += " -DAOE2_RUNTIME_DIAGNOSTICS=ON"
                command += " -DAOE2_ENABLE_HD_ASSETS=" + ("ON" if enable_hd_assets else "OFF")
                commands[index] = command
    return replace(base, build_dir=build_dir, commands=tuple(commands), test_commands=test_commands)


def image_build_command(spec: PlatformSpec, uid: int, gid: int) -> list:
    return [
        "docker", "--context", DOCKER_CONTEXT, "build",
        "-t", spec.image,
        "-f", str(REPO_ROOT / spec.dockerfile),
        "--build-arg", f"BUILD_UID={uid}",
        "--build-arg", f"BUILD_GID={gid}",
        str((REPO_ROOT / spec.dockerfile).parent),
    ]


def build_script(
    spec: PlatformSpec,
    jobs: int,
    test: bool = False,
    experimental_expanded_viewport: bool = False,
    experimental_native_graphics: bool = False,
    build_type: str = "Debug",
    enable_hd_assets: bool = False,
    switch_deko3d: bool = False,
) -> str:
    """Shell script run inside the container, failing on the first error."""
    build_dir = f"{CONTAINER_ROOT}/{spec.build_dir}"
    commands = list(spec.commands)
    if test:
        commands.extend(spec.test_commands)
    is_switch = spec.dockerfile.endswith("switch/Dockerfile")
    platform = "android" if spec.dockerfile.endswith("android/Dockerfile") else ("switch" if is_switch else "desktop")
    check_graphics_options(platform, experimental_expanded_viewport, experimental_native_graphics)
    if platform in ("desktop", "switch"):
        graphics_options = [
            "-DAOE2_EXPERIMENTAL_NATIVE_GRAPHICS=" + ("ON" if experimental_native_graphics else "OFF"),
        ]
        if is_switch:
            graphics_options.extend([
                "-DAOE2_EXPERIMENTAL_EXPANDED_VIEWPORT=" + ("ON" if experimental_expanded_viewport else "OFF"),
                "-DAOE2_SWITCH_DEKO3D_GS=" + ("ON" if switch_deko3d else "OFF"),
            ])
        configure_index = next(i for i, command in enumerate(commands) if command.startswith("cmake -S "))
        commands[configure_index] += " " + shlex.join(graphics_options)
    if spec.dockerfile.endswith("android/Dockerfile"):
        android_command_index = next(i for i, command in enumerate(commands) if "gradle --build-cache" in command)
        commands[android_command_index] += (
            f" -Paoe2EnableHdAssets={str(enable_hd_assets).lower()}"
            f" -Paoe2BuildType={build_type.lower()}"
        )
    else:
        configure_index = next(i for i, command in enumerate(commands) if command.startswith("cmake -S "))
        if "-DAOE2_ENABLE_HD_ASSETS=" not in commands[configure_index]:
            commands[configure_index] += " -DAOE2_ENABLE_HD_ASSETS=" + ("ON" if enable_hd_assets else "OFF")
    commands.insert(0, hd_stage_command(platform) if enable_hd_assets else
                    "printf '%s\\n' 'HD assets disabled at build time; skipping staging'")
    steps = [command.format(jobs=jobs, build_dir=build_dir) for command in commands]
    return "set -euo pipefail\n" + "\n".join(steps) + "\n"


def external_build_mount(build_root: Path = REPO_ROOT / "build") -> list:
    """Mount flags for a `build` symlink that points at another disk (e.g. an SSD); empty for a plain directory.

    The target is mounted at its own absolute path so the symlink resolves the same way inside the container.
    """
    if not build_root.is_symlink():
        return []
    target = build_root.resolve(strict=True)
    return ["-v", f"{target}:{target}"]


def container_run_command(spec: PlatformSpec, args: argparse.Namespace) -> list:
    name = container_name_for(args)
    platform = canonical_platform_name(args.platform)
    return [
        "docker", "--context", DOCKER_CONTEXT, "run", "--rm",
        f"--name={name}",
        f"--hostname={name}",
        f"--label=aoe2.platform={platform}",
        "--label=aoe2.role=build",
        f"--label=aoe2.container={name}",
        f"--memory={MEMORY_LIMIT}", f"--memory-swap={MEMORY_LIMIT}", f"--cpus={args.jobs}",
        "-e", "LC_ALL=C", "-e", "TZ=America/Sao_Paulo",
        "-v", f"{REPO_ROOT}:{CONTAINER_ROOT}",
        *external_build_mount(),
        *[flag for device in spec.devices for flag in ("--device", device)],
        "-w", CONTAINER_ROOT,
        spec.image, "bash", "-c", build_script(
            spec,
            args.jobs,
            getattr(args, "test", False),
            getattr(args, "experimental_expanded_viewport", False),
            getattr(args, "experimental_native_graphics", False),
            getattr(args, "build_type", "Release"),
            getattr(args, "enable_hd_assets", False),
            getattr(args, "switch_deko3d", False),
        ).replace(f"-Paoe2Abis={DEFAULT_ANDROID_ABIS}",
                  f"-Paoe2Abis={getattr(args, 'android_abis', DEFAULT_ANDROID_ABIS)}"),
    ]


def parse_args(argv: list) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    supported_platforms = sorted(set(PLATFORMS) | set(PLATFORM_ALIASES))
    parser.add_argument("--platform", required=True, choices=supported_platforms,
                        help=f"target platform ({', '.join(supported_platforms)})")
    parser.add_argument("--jobs", type=int, default=DEFAULT_JOBS,
                        help=f"number of parallel build jobs (default: {DEFAULT_JOBS})")
    parser.add_argument("--diagnostics", action="store_true",
                        help="build with verbose runtime traces into build/docker-<platform>-diagnostics")
    parser.add_argument("--build-type", choices=("Debug", "Release", "RelWithDebInfo"),
                        help="build configuration (default: Release; Debug with --diagnostics)")
    parser.add_argument("--enable-hd-assets", action="store_true",
                        help="opt in to HD asset staging and loader initialization (default: disabled)")
    parser.add_argument("--test", action="store_true",
                        help="run test suite inside the container after build")
    parser.add_argument("--experimental-expanded-viewport", action="store_true",
                        help="enable AOE2_EXPERIMENTAL_EXPANDED_VIEWPORT (Switch only)")
    parser.add_argument("--experimental-native-graphics", action="store_true",
                        help="enable AOE2_EXPERIMENTAL_NATIVE_GRAPHICS (desktop/pc and Switch)")
    parser.add_argument("--switch-deko3d", action="store_true",
                        help="build the opt-in GS->deko3d presenter (AOE2_SWITCH_DEKO3D_GS=ON, Switch only; default OFF)")
    parser.add_argument("--android-abis", choices=(DEFAULT_ANDROID_ABIS, "arm64-v8a", "x86_64"),
                        default=DEFAULT_ANDROID_ABIS,
                        help="Android architectures; arm64-v8a alone halves the build and is enough for a phone")
    parser.add_argument("--skip-extract", action="store_true", help="do not extract the owned ISO before building")
    parser.add_argument("--dry-run", action="store_true", help="print the docker commands without running them")
    args = parser.parse_args(argv)
    if args.build_type is None:
        args.build_type = "Debug" if args.diagnostics else "Release"
    return args


def main(argv: list | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        check_preflight(args)
        spec = select_spec(args.platform, args.diagnostics, args.build_type, args.enable_hd_assets)
    except PreflightError as error:
        sys.stderr.write(f"PREFLIGHT FAILED: {error}\n")
        return EXIT_PREFLIGHT
    commands = [image_build_command(spec, os.getuid(), os.getgid()), container_run_command(spec, args)]
    for command in commands:
        print("+ " + shlex.join(command[:12]) + (" ..." if len(command) > 12 else ""), flush=True)
        if args.dry_run:
            continue
        result = subprocess.run(command)
        if result.returncode != 0:
            return result.returncode
    return 0


if __name__ == "__main__":
    sys.exit(main())
