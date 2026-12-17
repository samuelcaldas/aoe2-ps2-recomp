// Tests for the GS backend seam: recording decorator, Deko3d skeleton mirroring, factory.
// Fork headers come from third_party/PS2Recomp (ps2xRuntime/include).
#include "runtime/gs/gs_deko3d_backend.h"
#include "runtime/gs/gs_recording_backend.h"
#if defined(GS_BACKEND_TESTS_WITH_FACTORY)
#include "runtime/gs/gs_backend_factory.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);  \
            std::exit(1);                                                        \
        }                                                                        \
    } while (0)

namespace
{
struct Calls
{
    int submits = 0, cluts = 0, transfers = 0, uploads = 0, presents = 0, flushes = 0, resets = 0;
};

class FakeBackend final : public GSRasterBackend
{
public:
    explicit FakeBackend(Calls *calls) : c(calls) {}
    void Initialize(uint8_t *, uint32_t) override {}
    void Reset() override { ++c->resets; }
    void Submit(const GSPrimitiveBatch &) override { ++c->submits; }
    void LoadClut(const GSTex0Reg &, const GSTexClutReg &) override { ++c->cluts; }
    void BeginTransfer(const GSTransferCommand &) override { ++c->transfers; }
    void UploadImage(const uint8_t *, uint32_t) override { ++c->uploads; }
    void Flush() override { ++c->flushes; }
    void TextureFlush() override {}
    void Sync(GSSyncReason) override {}
    PresentationFrame Present(const GSPresentationRequest &) override
    {
        ++c->presents;
        PresentationFrame frame;
        frame.pixels.assign(4, 0xAB);
        frame.width = frame.height = 1;
        return frame;
    }
    bool ClearFramebuffer(const GSContext &, uint32_t) override { return true; }
    uint32_t ConsumeLocalToHostBytes(uint8_t *, uint32_t) override { return 7; }
    uint32_t ReadVram(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) const override { return 0x1234; }
    void WriteVram(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) override {}
    void SnapshotVram(std::vector<uint8_t> &out) const override { out.assign(3, 1); }
    GSTransferSnapshot GetTransferSnapshot() const override { return {}; }

private:
    Calls *c;
};

GSPrimitiveBatch TexturedSprite(uint8_t psm)
{
    GSPrimitiveBatch batch;
    batch.state.prim.type = GS_PRIM_SPRITE;
    batch.state.prim.tme = true;
    batch.state.prim.abe = true;
    batch.state.context.tex0.psm = psm;
    batch.state.context.zbuf.zmask = true;
    return batch;
}

void RecorderCountsFeaturesAndForwards()
{
    Calls calls;
    GSRecordingBackend recorder(std::make_unique<FakeBackend>(&calls));
    recorder.Submit(TexturedSprite(19));
    recorder.Submit(TexturedSprite(19));
    recorder.Submit(TexturedSprite(20));
    GSTransferCommand transfer;
    transfer.direction = 0;
    recorder.BeginTransfer(transfer);
    recorder.UploadImage(nullptr, 64);
    CHECK(calls.submits == 3 && calls.transfers == 1 && calls.uploads == 1);
    const GSFeatureStats &stats = recorder.stats();
    CHECK(stats.submits == 3 && stats.texturedDraws == 3 && stats.alphaBlendDraws == 3);
    CHECK(stats.texturePsm.at(19) == 2 && stats.texturePsm.at(20) == 1);
    CHECK(stats.primTypes.at(GS_PRIM_SPRITE) == 3);
    CHECK(stats.zBufferedDraws == 0 && stats.uploadBytes == 64 && stats.transferDirection.at(0) == 1);
}

void RecorderWithoutInnerIsInert()
{
    GSRecordingBackend recorder;
    recorder.Submit(TexturedSprite(19));
    CHECK(!recorder.Present({}));
    CHECK(recorder.ReadVram(0, 0, 0, 0, 0) == 0);
    CHECK(recorder.stats().presents == 1);
    recorder.Reset();
    CHECK(recorder.stats().submits == 0);
}

void Deko3dMirrorsToDeviceAndShadowStaysAuthoritative()
{
    Calls calls;
    auto device = std::make_unique<NullGsGpuDevice>();
    NullGsGpuDevice *gpu = device.get();
    GSDeko3dBackend backend(std::make_unique<FakeBackend>(&calls), std::move(device));
    backend.Submit(TexturedSprite(19));
    backend.LoadClut({}, {});
    GSTransferCommand transfer;
    backend.BeginTransfer(transfer);
    backend.UploadImage(nullptr, 128);
    const PresentationFrame frame = backend.Present({});
    CHECK(gpu->draws == 1 && gpu->clutLoads == 1 && gpu->uploads == 1 && gpu->uploadBytes == 128 && gpu->frames == 1);
    CHECK(calls.submits == 1 && calls.cluts == 1 && calls.uploads == 1 && calls.presents == 1);
    CHECK(frame && frame.pixels.size() == 4);
    CHECK(backend.ReadVram(0, 0, 0, 0, 0) == 0x1234 && backend.ConsumeLocalToHostBytes(nullptr, 0) == 7);
}

class PresentingGpuDevice final : public NullGsGpuDevice
{
public:
    bool PresentFrame(const GSPresentationRequest &) override { return true; }
};

void PresentDirectContract()
{
    Calls calls;
    FakeBackend shadowOnly(&calls);
    CHECK(!shadowOnly.PresentDirect({}));
    CHECK(calls.presents == 0);

    GSDeko3dBackend notReady(std::make_unique<FakeBackend>(&calls), std::make_unique<NullGsGpuDevice>());
    CHECK(!notReady.PresentDirect({}));
    CHECK(calls.presents == 0);

    GSDeko3dBackend presenting(std::make_unique<FakeBackend>(&calls), std::make_unique<PresentingGpuDevice>());
    CHECK(presenting.PresentDirect({}));
    CHECK(calls.presents == 0); // no shadow Present and no pixel readback on the direct path

    PresentationFrame frame;
    CHECK(!frame.presentedOnGpu && !frame);
}

void GpuDeviceFactoryIsOverridable()
{
    SetGsGpuDeviceFactory({});
    CHECK(std::string(MakeGsGpuDevice()->Name()) == "null");
    struct Named final : NullGsGpuDevice { const char *Name() const override { return "custom"; } };
    SetGsGpuDeviceFactory([] { return std::make_unique<Named>(); });
    CHECK(std::string(MakeGsGpuDevice()->Name()) == "custom");
    SetGsGpuDeviceFactory({});
}

#if defined(GS_BACKEND_TESTS_WITH_FACTORY)
void FactorySelectsBackendByName()
{
    CHECK(MakeGsBackend("") != nullptr);
    CHECK(MakeGsBackend("cpu") != nullptr);
    CHECK(dynamic_cast<GSRecordingBackend *>(MakeGsBackend("cpu-trace").get()) != nullptr);
    CHECK(dynamic_cast<GSRecordingBackend *>(MakeGsBackend("bogus").get()) == nullptr);
#if defined(PS2X_GS_DEKO3D)
    CHECK(dynamic_cast<GSDeko3dBackend *>(MakeGsBackend("deko3d").get()) != nullptr);
#else
    CHECK(dynamic_cast<GSDeko3dBackend *>(MakeGsBackend("deko3d").get()) == nullptr);
#endif
}
#endif
} // namespace

int main()
{
    RecorderCountsFeaturesAndForwards();
    RecorderWithoutInnerIsInert();
    Deko3dMirrorsToDeviceAndShadowStaysAuthoritative();
    GpuDeviceFactoryIsOverridable();
    PresentDirectContract();
#if defined(GS_BACKEND_TESTS_WITH_FACTORY)
    FactorySelectsBackendByName();
#endif
    std::puts("gs_backend_tests: all passed");
    return 0;
}
