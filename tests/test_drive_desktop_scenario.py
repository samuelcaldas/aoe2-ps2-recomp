import unittest

from tools.drive_desktop_scenario import GPU_MAP_MARKER, SCENARIO_NAMES, boot_steps, build_scenario, is_profile_confirmation, menu_is_visible
from tools.scenarios import DESKTOP_MENUS, MAP_MARKER, MenuLayout, Press, Tap, UnresolvedLayoutError

MEASURED = MenuLayout(
    single_player=(458, 85),
    random_map=(458, 124),
    game_settings_neutral=(120, 290),
    game_settings_ok=(258, 408),
    start_game=(293, 409),
)


class DesktopScenarioTableTests(unittest.TestCase):
    def test_scenario_names_are_the_shared_set(self):
        self.assertEqual(SCENARIO_NAMES, ("main-menu", "single-player", "random-map-start", "calibration"))

    def test_campaign_scenarios_are_removed_with_a_clear_message(self):
        for name in ("campaign", "campaign-auto"):
            with self.subTest(name=name), self.assertRaises(ValueError) as raised:
                build_scenario(name, MEASURED)
            self.assertIn("removed", str(raised.exception))
            self.assertIn("random-map-start", str(raised.exception))

    def test_random_map_start_builds_from_the_measured_desktop_layout(self):
        names = [step.name for step in build_scenario("random-map-start", DESKTOP_MENUS)]
        self.assertIn("start-game", names)
        self.assertEqual(names[-1], "map")

    def test_random_map_start_is_boot_followed_by_the_shared_flow(self):
        steps = build_scenario("random-map-start", MEASURED)
        boot_count = len(boot_steps())
        self.assertEqual(steps[boot_count - 1].name, "profile-settle")
        self.assertEqual(steps[boot_count].name, "main-menu")
        self.assertEqual(steps[boot_count + 1].name, "single-player")
        self.assertEqual(steps[boot_count + 2].name, "single-player-menu")
        self.assertEqual(steps[-1].name, "map")

    def test_menu_scenarios_require_the_visible_destination(self):
        self.assertEqual(build_scenario("main-menu")[-1].state, "main_menu")
        self.assertEqual(build_scenario("single-player")[-1].state, "single_player_menu")
        self.assertTrue(menu_is_visible("main_menu", (" Multiplayer\n", "History")))
        self.assertTrue(menu_is_visible("single_player_menu", ("Random  Map", "Death Match")))
        self.assertFalse(menu_is_visible("single_player_menu", ("Multiplayer", "History")))
        self.assertFalse(menu_is_visible("main_menu", ("New Player", "Name")))
        self.assertFalse(menu_is_visible("main_menu", ("", "")))

    def test_only_the_profile_confirmation_is_safe_to_retry(self):
        self.assertTrue(is_profile_confirmation(("Is the name Anonymous", "correct?")))
        self.assertFalse(is_profile_confirmation(("New Player", "Name")))
        self.assertFalse(is_profile_confirmation(("Is the name Anonymous", "")))

    def test_strict_map_waits_for_the_gpu_frame_marker(self):
        normal = build_scenario("random-map-start", MEASURED)
        strict = build_scenario("random-map-start", MEASURED, strict_gpu=True)
        self.assertEqual(normal[:-1], strict[:-1])
        self.assertEqual(normal[-1].marker, MAP_MARKER)
        self.assertEqual(strict[-1].marker, GPU_MAP_MARKER)
        self.assertTrue(strict[-1].checkpoint)

    def test_boot_converts_keys_and_clicks_to_commands(self):
        steps = boot_steps()
        self.assertIsInstance(steps[0], Press)
        self.assertEqual(steps[0].button, "Return")
        self.assertIsInstance(steps[2], Tap)
        self.assertEqual(steps[2].point, (176, 64))

    def test_calibration_appends_pointer_moves_after_the_map(self):
        names = [step.name for step in build_scenario("calibration", MEASURED)]
        self.assertEqual(names[-2:], ["calib-100-120", "calib-520-380"])
        self.assertLess(names.index("map"), names.index("calib-100-120"))

    def test_unknown_scenario_is_rejected(self):
        with self.assertRaises(ValueError):
            build_scenario("does-not-exist", MEASURED)


if __name__ == "__main__":
    unittest.main()
