#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#include <commdlg.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#endif

namespace Cogent::Platform {

inline std::string ToLowerExt(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext;
}

inline bool Is3DModelExtension(const std::filesystem::path& p) {
    const std::string ext = ToLowerExt(p);
    return ext == ".fbx" || ext == ".gltf" || ext == ".glb" || ext == ".obj" || ext == ".blend";
}

inline bool IsTextureExtension(const std::filesystem::path& p) {
    const std::string ext = ToLowerExt(p);
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp";
}

inline bool IsAudioExtension(const std::filesystem::path& p) {
    const std::string ext = ToLowerExt(p);
    return ext == ".wav" || ext == ".mp3" || ext == ".ogg";
}

// [FIX-103] Supported skeletal/keyframe animation clip extensions
inline bool IsAnimationExtension(const std::filesystem::path& p) {
    const std::string ext = ToLowerExt(p);
    return ext == ".fbx" || ext == ".gltf" || ext == ".glb" || ext == ".canim";
}

inline std::vector<std::string> ScanFolderForAnimations(const std::string& folderPath, bool recursive = true) {
    std::vector<std::string> results;
    std::error_code ec;
    std::filesystem::path root(folderPath);
    if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
        return results;
    }
    if (recursive) {
        for (auto it = std::filesystem::recursive_directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (!ec && it->is_regular_file(ec) && IsAnimationExtension(it->path())) {
                results.push_back(it->path().string());
            }
        }
    } else {
        for (auto it = std::filesystem::directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (!ec && it->is_regular_file(ec) && IsAnimationExtension(it->path())) {
                results.push_back(it->path().string());
            }
        }
    }
    std::sort(results.begin(), results.end());
    return results;
}

inline bool IsSupportedAssetExtension(const std::filesystem::path& p) {
    return Is3DModelExtension(p) || IsTextureExtension(p) || IsAudioExtension(p);
}

inline const char* ClassifyAssetBadge(const std::filesystem::path& p) {
    if (Is3DModelExtension(p)) return "3D";
    if (IsTextureExtension(p)) return "TEX";
    if (IsAudioExtension(p))   return "SFX";
    return "FILE";
}

inline std::vector<std::string> ScanFolderForAssets(const std::string& folderPath, bool recursive = true, bool modelsOnly = false) {
    std::vector<std::string> results;
    std::error_code ec;
    std::filesystem::path root(folderPath);
    if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
        return results;
    }

    auto acceptFile = [&](const std::filesystem::path& fp) {
        if (modelsOnly) return Is3DModelExtension(fp);
        return IsSupportedAssetExtension(fp);
    };

    if (recursive) {
        for (auto it = std::filesystem::recursive_directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            if (!ec && it->is_regular_file(ec) && acceptFile(it->path())) {
                results.push_back(it->path().string());
            }
        }
    } else {
        for (auto it = std::filesystem::directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
            if (!ec && it->is_regular_file(ec) && acceptFile(it->path())) {
                results.push_back(it->path().string());
            }
        }
    }

    std::sort(results.begin(), results.end());
    return results;
}

#ifdef _WIN32
inline std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr || !wstr[0]) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

// Native Windows Explorer Multi-File Picker (IFileOpenDialog, zero COM leaks)
inline std::vector<std::string> PickFilesNative(const wchar_t* title = L"Select Asset File(s)", bool allowMultiSelect = true, bool modelsOnly = false) {
    std::vector<std::string> results;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    IFileOpenDialog* pDialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog));
    if (SUCCEEDED(hr) && pDialog) {
        DWORD opts = 0;
        if (SUCCEEDED(pDialog->GetOptions(&opts))) {
            opts |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST;
            if (allowMultiSelect) opts |= FOS_ALLOWMULTISELECT;
            pDialog->SetOptions(opts);
        }
        if (title) pDialog->SetTitle(title);

        if (modelsOnly) {
            const COMDLG_FILTERSPEC filters[] = {
                { L"3D Models & Rigs (*.fbx;*.gltf;*.glb;*.obj;*.blend)", L"*.fbx;*.gltf;*.glb;*.obj;*.blend" },
                { L"Blender Files (*.blend)", L"*.blend" },
                { L"All Files (*.*)", L"*.*" }
            };
            pDialog->SetFileTypes(3, filters);
            pDialog->SetFileTypeIndex(1);
        } else {
            const COMDLG_FILTERSPEC filters[] = {
                { L"All Supported Assets (*.fbx;*.gltf;*.glb;*.obj;*.blend;*.png;*.jpg;*.tga;*.wav;*.mp3;*.ogg)", L"*.fbx;*.gltf;*.glb;*.obj;*.blend;*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.wav;*.mp3;*.ogg" },
                { L"3D Models & Rigs (*.fbx;*.gltf;*.glb;*.obj;*.blend)", L"*.fbx;*.gltf;*.glb;*.obj;*.blend" },
                { L"Blender Files (*.blend)", L"*.blend" },
                { L"Textures (*.png;*.jpg;*.jpeg;*.tga;*.bmp)", L"*.png;*.jpg;*.jpeg;*.tga;*.bmp" },
                { L"Audio Clips (*.wav;*.mp3;*.ogg;*.flac)", L"*.wav;*.mp3;*.ogg;*.flac" },
                { L"All Files (*.*)", L"*.*" }
            };
            pDialog->SetFileTypes(6, filters);
            pDialog->SetFileTypeIndex(1);
        }

        if (SUCCEEDED(pDialog->Show(nullptr))) {
            IShellItemArray* pItems = nullptr;
            if (SUCCEEDED(pDialog->GetResults(&pItems)) && pItems) {
                DWORD count = 0;
                pItems->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* pItem = nullptr;
                    if (SUCCEEDED(pItems->GetItemAt(i, &pItem)) && pItem) {
                        PWSTR pszPath = nullptr;
                        if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                            std::string utf8 = WideToUtf8(pszPath);
                            if (!utf8.empty()) results.push_back(std::move(utf8));
                            CoTaskMemFree(pszPath);
                        }
                        pItem->Release();
                    }
                }
                pItems->Release();
            }
        }
        pDialog->Release();
    }

    if (shouldUninit) CoUninitialize();
    return results;
}

// [FIX-29] Native Windows Explorer Multi-File Audio Picker (*.wav;*.mp3;*.ogg;*.flac)
inline std::vector<std::string> PickAudioFilesNative(const wchar_t* title = L"Import Audio Clip(s)", bool allowMultiSelect = true) {
    std::vector<std::string> results;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    IFileOpenDialog* pDialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog));
    if (SUCCEEDED(hr) && pDialog) {
        DWORD opts = 0;
        if (SUCCEEDED(pDialog->GetOptions(&opts))) {
            opts |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST;
            if (allowMultiSelect) opts |= FOS_ALLOWMULTISELECT;
            pDialog->SetOptions(opts);
        }
        if (title) pDialog->SetTitle(title);

        const COMDLG_FILTERSPEC filters[] = {
            { L"Audio Clips (*.wav;*.mp3;*.ogg;*.flac)", L"*.wav;*.mp3;*.ogg;*.flac" },
            { L"WAV Audio (*.wav)", L"*.wav" },
            { L"MP3 Audio (*.mp3)", L"*.mp3" },
            { L"OGG / FLAC (*.ogg;*.flac)", L"*.ogg;*.flac" },
            { L"All Files (*.*)", L"*.*" }
        };
        pDialog->SetFileTypes(5, filters);
        pDialog->SetFileTypeIndex(1);

        if (SUCCEEDED(pDialog->Show(nullptr))) {
            IShellItemArray* pItems = nullptr;
            if (SUCCEEDED(pDialog->GetResults(&pItems)) && pItems) {
                DWORD count = 0;
                pItems->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* pItem = nullptr;
                    if (SUCCEEDED(pItems->GetItemAt(i, &pItem)) && pItem) {
                        PWSTR pszPath = nullptr;
                        if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                            std::string utf8 = WideToUtf8(pszPath);
                            if (!utf8.empty()) results.push_back(std::move(utf8));
                            CoTaskMemFree(pszPath);
                        }
                        pItem->Release();
                    }
                }
                pItems->Release();
            }
        }
        pDialog->Release();
    }

    if (shouldUninit) CoUninitialize();
    return results;
}

// [FIX-35] Native Windows Explorer Image Picker for Custom VFX Particle Sprites / Flipbooks
inline std::string PickImageFileNative(const wchar_t* title = L"Import Custom Particle Image (PNG/JPG/TGA)") {
    std::string result;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    IFileOpenDialog* pDialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog));
    if (SUCCEEDED(hr) && pDialog) {
        DWORD opts = 0;
        if (SUCCEEDED(pDialog->GetOptions(&opts))) {
            opts |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST;
            pDialog->SetOptions(opts);
        }
        if (title) pDialog->SetTitle(title);

        const COMDLG_FILTERSPEC filters[] = {
            { L"Particle Images (*.png;*.jpg;*.jpeg;*.tga;*.bmp)", L"*.png;*.jpg;*.jpeg;*.tga;*.bmp" },
            { L"PNG with Alpha (*.png)", L"*.png" },
            { L"TGA / JPG / BMP (*.tga;*.jpg;*.jpeg;*.bmp)", L"*.tga;*.jpg;*.jpeg;*.bmp" },
            { L"All Files (*.*)", L"*.*" }
        };
        pDialog->SetFileTypes(4, filters);
        pDialog->SetFileTypeIndex(1);

        if (SUCCEEDED(pDialog->Show(nullptr))) {
            IShellItem* pItem = nullptr;
            if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    result = WideToUtf8(pszPath);
                    CoTaskMemFree(pszPath);
                }
                pItem->Release();
            }
        }
        pDialog->Release();
    }

    if (shouldUninit) CoUninitialize();
    return result;
}

// [FIX-35] Native Windows Explorer Picker for Custom VFX Presets (*.cvfx)
inline std::string PickVFXPresetFileNative(const wchar_t* title = L"Load Custom VFX Preset (.cvfx)") {
    std::string result;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    IFileOpenDialog* pDialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog));
    if (SUCCEEDED(hr) && pDialog) {
        DWORD opts = 0;
        if (SUCCEEDED(pDialog->GetOptions(&opts))) {
            opts |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST;
            pDialog->SetOptions(opts);
        }
        if (title) pDialog->SetTitle(title);

        const COMDLG_FILTERSPEC filters[] = {
            { L"COGENT VFX Preset (*.cvfx)", L"*.cvfx" },
            { L"All Files (*.*)", L"*.*" }
        };
        pDialog->SetFileTypes(2, filters);
        pDialog->SetFileTypeIndex(1);

        if (SUCCEEDED(pDialog->Show(nullptr))) {
            IShellItem* pItem = nullptr;
            if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    result = WideToUtf8(pszPath);
                    CoTaskMemFree(pszPath);
                }
                pItem->Release();
            }
        }
        pDialog->Release();
    }

    if (shouldUninit) CoUninitialize();
    return result;
}

// [FIX-103] Native Windows Explorer Multi-File Picker for Animation Clips (*.fbx;*.gltf;*.glb;*.canim)
inline std::vector<std::string> PickAnimationFilesNative(
    const wchar_t* title = L"Import Animation Clip(s) (.fbx / .gltf / .glb / .canim)",
    bool allowMultiSelect = true)
{
    std::vector<std::string> results;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    IFileOpenDialog* pDialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog));
    if (SUCCEEDED(hr) && pDialog) {
        DWORD opts = 0;
        if (SUCCEEDED(pDialog->GetOptions(&opts))) {
            opts |= FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST;
            if (allowMultiSelect) opts |= FOS_ALLOWMULTISELECT;
            pDialog->SetOptions(opts);
        }
        if (title) pDialog->SetTitle(title);

        const COMDLG_FILTERSPEC filters[] = {
            { L"Animation Files (*.fbx;*.gltf;*.glb;*.canim)", L"*.fbx;*.gltf;*.glb;*.canim" },
            { L"FBX Animation (*.fbx)", L"*.fbx" },
            { L"glTF / GLB Animation (*.gltf;*.glb)", L"*.gltf;*.glb" },
            { L"COGENT Clip (*.canim)", L"*.canim" },
            { L"All Files (*.*)", L"*.*" }
        };
        pDialog->SetFileTypes(5, filters);
        pDialog->SetFileTypeIndex(1);

        if (SUCCEEDED(pDialog->Show(nullptr))) {
            IShellItemArray* pItems = nullptr;
            if (SUCCEEDED(pDialog->GetResults(&pItems)) && pItems) {
                DWORD count = 0;
                pItems->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* pItem = nullptr;
                    if (SUCCEEDED(pItems->GetItemAt(i, &pItem)) && pItem) {
                        PWSTR pszPath = nullptr;
                        if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                            std::string utf8 = WideToUtf8(pszPath);
                            if (!utf8.empty()) results.push_back(std::move(utf8));
                            CoTaskMemFree(pszPath);
                        }
                        pItem->Release();
                    }
                }
                pItems->Release();
            }
        }
        pDialog->Release();
    }

    if (shouldUninit) CoUninitialize();
    return results;
}

// [FIX-40 / FIX-103] Single-file wrapper (delegates to PickAnimationFilesNative)
/* [OLD CODE - single-file only IFileOpenDialog without FOS_ALLOWMULTISELECT]
inline std::string PickAnimationFileNative(const wchar_t* title = L"Import Animation Clip (.fbx / .gltf / .glb / .canim)") { ... }
*/
inline std::string PickAnimationFileNative(const wchar_t* title = L"Import Animation Clip (.fbx / .gltf / .glb / .canim)") {
    auto files = PickAnimationFilesNative(title, false);
    return files.empty() ? std::string{} : files.front();
}

// [FIX-46] Native Windows Explorer Save/Load Dialog for Scene Shader Style (.cshader)
inline std::string PickShaderPresetFileNative(bool saveMode, const wchar_t* title = nullptr) {
    std::string result;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    const COMDLG_FILTERSPEC filters[] = {
        { L"COGENT Scene Shader (*.cshader)", L"*.cshader" },
        { L"All Files (*.*)", L"*.*" }
    };

    if (saveMode) {
        IFileSaveDialog* pDialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog))) && pDialog) {
            DWORD opts = 0;
            if (SUCCEEDED(pDialog->GetOptions(&opts))) {
                pDialog->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
            }
            pDialog->SetTitle(title ? title : L"Save Scene Shader Style (.cshader)");
            pDialog->SetFileTypes(2, filters);
            pDialog->SetDefaultExtension(L"cshader");
            pDialog->SetFileName(L"MyStyle.cshader");
            if (SUCCEEDED(pDialog->Show(nullptr))) {
                IShellItem* pItem = nullptr;
                if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem) {
                    PWSTR pszPath = nullptr;
                    if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                        result = WideToUtf8(pszPath);
                        CoTaskMemFree(pszPath);
                    }
                    pItem->Release();
                }
            }
            pDialog->Release();
        }
    } else {
        IFileOpenDialog* pDialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog))) && pDialog) {
            DWORD opts = 0;
            if (SUCCEEDED(pDialog->GetOptions(&opts))) {
                pDialog->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
            }
            pDialog->SetTitle(title ? title : L"Load Scene Shader Style (.cshader)");
            pDialog->SetFileTypes(2, filters);
            if (SUCCEEDED(pDialog->Show(nullptr))) {
                IShellItem* pItem = nullptr;
                if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem) {
                    PWSTR pszPath = nullptr;
                    if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                        result = WideToUtf8(pszPath);
                        CoTaskMemFree(pszPath);
                    }
                    pItem->Release();
                }
            }
            pDialog->Release();
        }
    }

    if (shouldUninit) CoUninitialize();
    return result;
}

// [FIX-62] Native Windows File Dialog for Reusable Prefabs (.cprefab)
inline std::string PickPrefabFileNative(bool saveMode, const wchar_t* title = nullptr) {
    std::string result;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    const COMDLG_FILTERSPEC filters[] = {
        { L"COGENT Prefab (*.cprefab)", L"*.cprefab" },
        { L"All Files (*.*)", L"*.*" }
    };

    if (saveMode) {
        IFileSaveDialog* pDialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog))) && pDialog) {
            DWORD opts = 0;
            if (SUCCEEDED(pDialog->GetOptions(&opts))) {
                pDialog->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_OVERWRITEPROMPT);
            }
            pDialog->SetTitle(title ? title : L"Save Actor as Reusable Prefab (.cprefab)");
            pDialog->SetFileTypes(2, filters);
            pDialog->SetDefaultExtension(L"cprefab");
            pDialog->SetFileName(L"NewPrefab.cprefab");
            if (SUCCEEDED(pDialog->Show(nullptr))) {
                IShellItem* pItem = nullptr;
                if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem) {
                    PWSTR pszPath = nullptr;
                    if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                        result = WideToUtf8(pszPath);
                        CoTaskMemFree(pszPath);
                    }
                    pItem->Release();
                }
            }
            pDialog->Release();
        }
    } else {
        IFileOpenDialog* pDialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog))) && pDialog) {
            DWORD opts = 0;
            if (SUCCEEDED(pDialog->GetOptions(&opts))) {
                pDialog->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
            }
            pDialog->SetTitle(title ? title : L"Instantiate Prefab (.cprefab)");
            pDialog->SetFileTypes(2, filters);
            if (SUCCEEDED(pDialog->Show(nullptr))) {
                IShellItem* pItem = nullptr;
                if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem) {
                    PWSTR pszPath = nullptr;
                    if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                        result = WideToUtf8(pszPath);
                        CoTaskMemFree(pszPath);
                    }
                    pItem->Release();
                }
            }
            pDialog->Release();
        }
    }

    if (shouldUninit) CoUninitialize();
    return result;
}

// Native Windows Explorer Folder Picker (IFileOpenDialog with FOS_PICKFOLDERS)
inline std::string PickFolderNative(const wchar_t* title = L"Select Asset Folder to Import") {
    std::string result;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool shouldUninit = SUCCEEDED(hrInit);

    IFileOpenDialog* pDialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&pDialog));
    if (SUCCEEDED(hr) && pDialog) {
        DWORD opts = 0;
        if (SUCCEEDED(pDialog->GetOptions(&opts))) {
            opts |= FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
            pDialog->SetOptions(opts);
        }
        if (title) pDialog->SetTitle(title);

        if (SUCCEEDED(pDialog->Show(nullptr))) {
            IShellItem* pItem = nullptr;
            if (SUCCEEDED(pDialog->GetResult(&pItem)) && pItem) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    result = WideToUtf8(pszPath);
                    CoTaskMemFree(pszPath);
                }
                pItem->Release();
            }
        }
        pDialog->Release();
    }

    if (shouldUninit) CoUninitialize();
    return result;
}
#else
inline std::vector<std::string> PickFilesNative(const wchar_t* = nullptr, bool = true, bool = false) { return {}; }
inline std::vector<std::string> PickAudioFilesNative(const wchar_t* = nullptr, bool = true) { return {}; }
inline std::string PickImageFileNative(const wchar_t* = nullptr) { return {}; }
inline std::string PickVFXPresetFileNative(const wchar_t* = nullptr) { return {}; }
inline std::vector<std::string> PickAnimationFilesNative(const wchar_t* = nullptr, bool = true) { return {}; }
inline std::string PickAnimationFileNative(const wchar_t* = nullptr) { return {}; }
inline std::string PickShaderPresetFileNative(bool, const wchar_t* = nullptr) { return {}; }
inline std::string PickPrefabFileNative(bool, const wchar_t* = nullptr) { return {}; }
inline std::string PickFolderNative(const wchar_t* = nullptr) { return {}; }
#endif

} // namespace Cogent::Platform
