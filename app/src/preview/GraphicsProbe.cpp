#include "GraphicsProbe.h"

#include <QCoreApplication>

#ifdef Q_OS_WIN
#include <d3d11.h>
#include <dxgi.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#endif

namespace plynth::app {

namespace {

int chosenIndex = 0;
std::string chosenName;

}

// Picks the adapter Windows rates as high performance and keeps its list position for the probe and for Qt.
void chooseGraphicsAdapter()
{
#ifdef Q_OS_WIN
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
        return;
    ComPtr<IDXGIAdapter1> first;
    if (FAILED(factory->EnumAdapters1(0, &first)))
        return;
    DXGI_ADAPTER_DESC1 firstDescription{};
    first->GetDesc1(&firstDescription);
    chosenName = QString::fromWCharArray(firstDescription.Description).toStdString();
    ComPtr<IDXGIFactory6> factory6;
    if (qEnvironmentVariableIsSet("QT_D3D_ADAPTER_INDEX") || FAILED(factory.As(&factory6)))
        return;
    ComPtr<IDXGIAdapter1> best;
    if (FAILED(factory6->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&best))))
        return;
    DXGI_ADAPTER_DESC1 bestDescription{};
    best->GetDesc1(&bestDescription);
    for (UINT index = 0;; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(index, &adapter)))
            return;
        DXGI_ADAPTER_DESC1 description{};
        adapter->GetDesc1(&description);
        if (description.AdapterLuid.HighPart == bestDescription.AdapterLuid.HighPart &&
            description.AdapterLuid.LowPart == bestDescription.AdapterLuid.LowPart) {
            chosenIndex = static_cast<int>(index);
            chosenName = QString::fromWCharArray(description.Description).toStdString();
            if (index != 0)
                qputenv("QT_D3D_ADAPTER_INDEX", QByteArray::number(static_cast<int>(index)));
            return;
        }
    }
#endif
}

std::string chosenAdapterName()
{
    return chosenName;
}

long long graphicsMemoryBytes()
{
#ifdef Q_OS_WIN
    using Microsoft::WRL::ComPtr;
    bool named = false;
    const int wanted = qEnvironmentVariableIntValue("QT_D3D_ADAPTER_INDEX", &named);
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
        FAILED(factory->EnumAdapters1(static_cast<UINT>(named && wanted >= 0 ? wanted : chosenIndex), &adapter)))
        return 0;
    DXGI_ADAPTER_DESC1 description{};
    if (FAILED(adapter->GetDesc1(&description)) || (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
        return 0;
    long long bytes = static_cast<long long>(description.DedicatedVideoMemory);
    ComPtr<IDXGIAdapter3> adapter3;
    DXGI_QUERY_VIDEO_MEMORY_INFO allowed{};
    if (SUCCEEDED(adapter.As(&adapter3)) &&
        SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &allowed)) && allowed.Budget > 0 &&
        static_cast<long long>(allowed.Budget) < bytes)
        bytes = static_cast<long long>(allowed.Budget);
    return bytes;
#else
    return 0;
#endif
}

// Creates a Direct3D 11 device on the first graphics card and reads its name.
plynth::GraphicsProbe probeGraphics()
{
    plynth::GraphicsProbe probe;
#ifdef Q_OS_WIN
    using Microsoft::WRL::ComPtr;
    probe.api = "Direct3D 11";
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        probe.problem = "The graphics system of Windows could not be started.";
        return probe;
    }
    ComPtr<IDXGIAdapter1> adapter;
    if (FAILED(factory->EnumAdapters1(static_cast<UINT>(chosenIndex), &adapter))) {
        probe.problem = "No graphics card was found.";
        return probe;
    }
    DXGI_ADAPTER_DESC1 description{};
    adapter->GetDesc1(&description);
    probe.device = QString::fromWCharArray(description.Description).toStdString();

    const D3D_FEATURE_LEVEL wanted[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    ComPtr<ID3D11Device> device;
    D3D_FEATURE_LEVEL got{};
    const HRESULT created = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, wanted, 2,
                                              D3D11_SDK_VERSION, &device, &got, nullptr);
    if (FAILED(created)) {
        probe.problem = "The graphics card or its driver cannot run the 3D preview.";
        return probe;
    }
    probe.ok = true;
#else
    probe.problem = "The 3D preview is only checked on Windows.";
#endif
    return probe;
}

// The probe made once, the first time something asks.
const plynth::GraphicsProbe& appGraphics()
{
    static const plynth::GraphicsProbe probe = probeGraphics();
    return probe;
}

}
