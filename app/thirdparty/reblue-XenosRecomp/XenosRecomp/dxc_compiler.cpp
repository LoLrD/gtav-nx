#include "dxc_compiler.h"

#include <fstream>
#include <iterator>
#include <thread>

static const std::filesystem::path& cacheDir()
{
    static const std::filesystem::path dir = [] {
        const char* value = std::getenv("BANJO_DXC_CACHE");
        return std::filesystem::path(value && *value ? value : "");
    }();
    return dir;
}

static std::filesystem::path cachePath(const std::string& shaderSource, bool compilePixelShader, bool compileLibrary,
                                       bool compileSpirv, bool deko3d)
{
    static const std::string id = [] {
        const char* value = std::getenv("BANJO_DXC_CACHE_ID");
        return std::string(value ? value : "");
    }();
    std::string key = fmt::format("{}\n{}{}{}{}\n", id, int(compilePixelShader), int(compileLibrary), int(compileSpirv),
                                  int(deko3d));
    key += shaderSource;
    const XXH128_hash_t hash = XXH3_128bits(key.data(), key.size());
    return cacheDir() / fmt::format("{:016x}{:016x}.bin", hash.high64, hash.low64);
}

DxcCompiler::DxcCompiler()
{
    HRESULT hr = DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(&dxcCompiler));
    assert(SUCCEEDED(hr));
    hr = DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(&dxcUtils));
    assert(SUCCEEDED(hr));
}

DxcCompiler::~DxcCompiler()
{
    dxcUtils->Release();
    dxcCompiler->Release();
}

IDxcBlob* DxcCompiler::compile(const std::string& shaderSource, bool compilePixelShader, bool compileLibrary, bool compileSpirv,
                               bool deko3d)
{
    if (cacheDir().empty())
        return compileUncached(shaderSource, compilePixelShader, compileLibrary, compileSpirv, deko3d);

    const std::filesystem::path path = cachePath(shaderSource, compilePixelShader, compileLibrary, compileSpirv, deko3d);
    if (std::ifstream in{path, std::ios::binary})
    {
        const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        IDxcBlobEncoding* blob = nullptr;
        if (!bytes.empty() &&
            SUCCEEDED(dxcUtils->CreateBlob(bytes.data(), uint32_t(bytes.size()), DXC_CP_ACP, &blob)))
        {
            std::error_code ec;
            std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), ec);
            return blob;
        }
    }

    IDxcBlob* object = compileUncached(shaderSource, compilePixelShader, compileLibrary, compileSpirv, deko3d);
    if (object != nullptr)
    {
        std::error_code ec;
        std::filesystem::create_directories(cacheDir(), ec);
        std::filesystem::path temp = path;
        temp += fmt::format(".{}", std::hash<std::thread::id>{}(std::this_thread::get_id()));
        {
            std::ofstream out{temp, std::ios::binary | std::ios::trunc};
            out.write(static_cast<const char*>(object->GetBufferPointer()), std::streamsize(object->GetBufferSize()));
        }
        std::filesystem::rename(temp, path, ec);
    }
    return object;
}

IDxcBlob* DxcCompiler::compileUncached(const std::string& shaderSource, bool compilePixelShader, bool compileLibrary,
                                       bool compileSpirv, bool deko3d)
{
    DxcBuffer source{};
    source.Ptr = shaderSource.c_str();
    source.Size = shaderSource.size();

    const wchar_t* args[32]{};
    uint32_t argCount = 0;

    const wchar_t* target = nullptr;
    if (compileLibrary)
    {
        assert(!compileSpirv);
        target = L"-T lib_6_3";
    }
    else
    {
        if (compilePixelShader)
            target = L"-T ps_6_0";
        else
            target = L"-T vs_6_0";
    }

    args[argCount++] = target;
    args[argCount++] = L"-HV 2021";
    args[argCount++] = L"-all-resources-bound";

    if (compileSpirv)
    {
        args[argCount++] = L"-spirv";
        args[argCount++] = L"-fvk-use-dx-layout";

        // banjo-nx: deko3d 0.5.0 with its upper-left origin maps D3D's clip space (y up) to the top row as it is.
        if (!compilePixelShader && !deko3d)
            args[argCount++] = L"-fvk-invert-y";
        if (deko3d)
            args[argCount++] = L"-DBANJO_DEKO3D";
    }
    else
    {
        args[argCount++] = L"-Wno-ignored-attributes";
        args[argCount++] = L"-Qstrip_reflect";
    }

    args[argCount++] = L"-Qstrip_debug";

    // Keep the HLSL preprocessor in step with how this tool was built so
    // shader_common.h selects the matching constant layout.
#ifdef REBLUE_RECOMP
    args[argCount++] = L"-DREBLUE_RECOMP";
#elif defined(RENUT_RECOMP)
    args[argCount++] = L"-DRENUT_RECOMP";
#elif defined(UNLEASHED_RECOMP)
    args[argCount++] = L"-DUNLEASHED_RECOMP";
#endif

    IDxcResult* result = nullptr;
    HRESULT hr = dxcCompiler->Compile(&source, args, argCount, nullptr, IID_PPV_ARGS(&result));

    IDxcBlob* object = nullptr;
    if (SUCCEEDED(hr))
    {
        assert(result != nullptr);

        HRESULT status;
        hr = result->GetStatus(&status);
        assert(SUCCEEDED(hr));

        if (FAILED(status))
        {
            if (result->HasOutput(DXC_OUT_ERRORS))
            {
                IDxcBlobUtf8* errors = nullptr;
                hr = result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr);
                assert(SUCCEEDED(hr) && errors != nullptr);

                fputs(errors->GetStringPointer(), stderr);

                errors->Release();
            }
        }
        else
        {
            hr = result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(&object), nullptr);
            assert(SUCCEEDED(hr) && object != nullptr);
        }

        result->Release();
    }
    else
    {
        assert(result == nullptr);
    }

    return object;
}
