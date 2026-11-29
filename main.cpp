// ============================================================
// GlassTaskbar - TO'LIQ ISHLAYDIGAN main.cpp (yagona fayl)
// Windows 11 Taskbar orqa fonini olib tashlash
// ============================================================
// QANDAY BUILD QILINADI:
//  Bitta main.cpp dan 2 xil output chiqadi (preprocessor bilan):
//   a) GlassHook.dll -> /DGLASS_HOOK_DLL /LD bilan compile qil
//   b) GlassTaskbar.exe -> hech narsa qo'shmasdan compile qil
//  (build.yml ichida aynan shu tarzda ikkalasi ham main.cpp dan quriladi)
//
//  Visual Studio'da qo'lda qilsang:
//   1) GlassHook.dll -> DLL loyiha, Preprocessor ga GLASS_HOOK_DLL qo'sh
//   2) GlassTaskbar.exe -> EXE loyiha, hech narsa qo'shmasdan
//   3) Ikkalasini ham x64 / Release da build qil
//      (x86 bo'lsa 64-bit explorer.exe ga inject bo'lmaydi!)
//   4) GlassHook.dll va GlassTaskbar.exe ni BITTA papkaga qo'y
//   5) GlassTaskbar.exe ni Admin sifatida ishga tushir
//      va "Yoqish" tugmasini bos
//
// QANDAY ISHLAYDI:
//  EXE -> GlassHook.dll ni explorer.exe ga inject qiladi
//  DLL -> XAML Diagnostics orqali BackgroundFill ni topib
//         Visibility=Collapsed + Fill=Transparent qiladi
//       + SetWindowCompositionAttribute orqali taskbar'ni
//         shaffof qiladi (fallback)
//
// DIAGNOSTIKA (yangi):
//  Ishlamasa, C:\Users\Public\glass_log.txt ni oching va menga
//  tashlang - u yerda:
//   - explorer.exe ichidagi barcha "Xaml" nomli modullar ro'yxati
//   - har bir connection-string urinishi va uning HRESULT natijasi
//   - XAML tree'dan topilgan/ YOKI topilmagan elementlar ro'yxati
//  shular yozilgan bo'ladi - shu orqali aniq nima ishlamayotganini
//  topish mumkin.
//
// LOG: C:\Users\Public\glass_log.txt
// ============================================================
// UNICODE / _UNICODE build.yml/komandadan /DUNICODE /D_UNICODE orqali
// beriladi - shu bois bu yerda qayta #define qilinmaydi (aks holda
// "macro redefinition" warning chiqadi).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <oleauto.h>
#include <xamlom.h>
#include <inspectable.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <algorithm>
#include <fstream>
#include <cmath>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "shell32.lib")

void LogMsg(const std::wstring& msg)
{
    std::wofstream f(L"C:\\Users\\Public\\glass_log.txt", std::ios::app);
    if (f.is_open()) f << msg << L"\n";
}

static const CLSID CLSID_GlassHook = { 0x361c3466, 0x8573, 0x4e2a, { 0xb1, 0xb2, 0x9d, 0x1c, 0x7f, 0x4d, 0x8a, 0x11 } };

// Ikkala tomonda ham kerak bo'ladigan: bitta string ichida (case-insensitive)
// qidiruv - module nomlarini filtrlash uchun.
static bool ContainsNoCase(const std::wstring& haystack, const std::wstring& needle)
{
    auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) { return towlower(a) == towlower(b); });
    return it != haystack.end();
}

#ifdef GLASS_HOOK_DLL
// ============================================================
// DLL QISMI - explorer.exe ichida ishlaydi
// ============================================================

// explorer.exe (joriy process) ichida yuklangan, nomida "Xaml" so'zi
// bor barcha modullarni topadi. Bu qattiq kodlangan ikkita nomga
// (Windows.UI.Xaml.dll / Microsoft.UI.Xaml.dll) tayanishdan ko'ra
// ishonchliroq, chunki Windows versiyasiga qarab module nomi
// farq qilishi mumkin.
std::vector<std::wstring> FindLoadedXamlModules()
{
    std::vector<std::wstring> result;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE)
    {
        LogMsg(L"CreateToolhelp32Snapshot failed, GLE=" + std::to_wstring(GetLastError()));
        return result;
    }

    MODULEENTRY32W me = { sizeof(me) };
    if (Module32FirstW(snap, &me))
    {
        do
        {
            std::wstring name = me.szModule;
            if (ContainsNoCase(name, L"xaml"))
            {
                result.push_back(name);
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return result;
}

bool TrySetProperty(IVisualTreeService3* service, InstanceHandle elem, const wchar_t* propName, const wchar_t* typeName, const wchar_t* valueStr)
{
    BSTR bstrType = SysAllocString(typeName);
    BSTR bstrVal = SysAllocString(valueStr);
    InstanceHandle valHandle = 0;
    bool ok = false;

    HRESULT hrCreate = service->CreateInstance(bstrType, bstrVal, &valHandle);
    if (SUCCEEDED(hrCreate) && valHandle != 0)
    {
        unsigned int sourceCount = 0;
        PropertyChainSource* sources = nullptr;
        unsigned int propCount = 0;
        PropertyChainValue* props = nullptr;

        if (SUCCEEDED(service->GetPropertyValuesChain(elem, &sourceCount, &sources, &propCount, &props)))
        {
            bool found = false;
            for (unsigned int i = 0; i < propCount; i++)
            {
                if (props[i].PropertyName && wcscmp(props[i].PropertyName, propName) == 0)
                {
                    found = true;
                    HRESULT hr = service->SetProperty(elem, valHandle, props[i].Index);
                    LogMsg(std::wstring(L"  -> SetProperty ") + propName + L" = " + valueStr + L" HR=" + std::to_wstring(hr));
                    ok = SUCCEEDED(hr);
                    break;
                }
            }
            if (!found)
            {
                LogMsg(std::wstring(L"  !! Chain'da topilmadi: ") + propName);
            }
            if (sources) CoTaskMemFree(sources);
            if (props) CoTaskMemFree(props);
        }
    }
    else
    {
        LogMsg(std::wstring(L"  !! CreateInstance failed: ") + typeName + L" HR=" + std::to_wstring(hrCreate));
    }

    if (bstrType) SysFreeString(bstrType);
    if (bstrVal) SysFreeString(bstrVal);
    return ok;
}

void HideBackgroundElement(IVisualTreeService3* service, InstanceHandle elem, const std::wstring& name)
{
    LogMsg(L"Hide: [" + name + L"]");
    // 1. Eng ishonchlisi - ko'rinmas qilish
    TrySetProperty(service, elem, L"Visibility", L"Windows.UI.Xaml.Visibility", L"Collapsed");
    // 2. Rectangle uchun Fill ni shaffof qilish
    TrySetProperty(service, elem, L"Fill", L"Windows.UI.Xaml.Media.SolidColorBrush", L"#00000000");
    // 3. Grid / Border uchun Background ni shaffof qilish
    TrySetProperty(service, elem, L"Background", L"Windows.UI.Xaml.Media.SolidColorBrush", L"#00000000");
    // 4. Fallback - Opacity
    TrySetProperty(service, elem, L"Opacity", L"Windows.Foundation.Double", L"0");
}

struct VisualTreeTracker : IVisualTreeServiceCallback2
{
    LONG m_ref = 1;
    IVisualTreeService3* m_service = nullptr;
    int m_matchCount = 0;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IVisualTreeServiceCallback) || riid == __uuidof(IVisualTreeServiceCallback2))
        {
            *ppv = static_cast<IVisualTreeServiceCallback2*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG r = InterlockedDecrement(&m_ref);
        if (r == 0)
        {
            if (m_service) m_service->Release();
            delete this;
        }
        return r;
    }

    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation relation, VisualElement element, VisualMutationType mutationType) override
    {
        // VisualMutationType faqat Add va Remove qiymatlariga ega
        // ("Replace" degan a'zo yo'q - shu C2065 xatosining sababi edi).
        if (mutationType == Add && element.Handle != 0 && m_service)
        {
            std::wstring name = element.Name ? element.Name : L"";
            std::wstring type = element.Type ? element.Type : L"";

            // MUHIM: "TaskbarFrame" va "SystemTrayFrameGrid" BU YERDA
            // ATAYLAB OLIB TASHLANDI. Ular - butun taskbar va butun
            // system tray (ikonka/soat/wifi turadigan) konteynerining
            // O'ZI, fon emas! Ularni Collapsed qilish ichidagi hamma
            // narsani (ikonkalar, soat, wifi) ham yashirib qo'yadi -
            // aynan shu avvalgi "hammasi yo'qoldi" muammosining sababi
            // edi. Endi faqat chinakam fon-dekoratsiya elementlari
            // nishonga olinadi.
            if (name == L"BackgroundFill" ||
                name == L"BackgroundStroke" ||
                name == L"TaskbarBackground" ||
                name == L"SystemTrayFrameBackground" ||
                name == L"TaskbarBackgroundControl" ||
                name.find(L"Background") != std::wstring::npos)
            {
                m_matchCount++;
                LogMsg(L"Elem: Name=[" + name + L"] Type=[" + type + L"] (jami topilgan: " + std::to_wstring(m_matchCount) + L")");
                HideBackgroundElement(m_service, element.Handle, name);
            }
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle, VisualElementState, LPCWSTR) override
    {
        return S_OK;
    }
};

static VisualTreeTracker* g_tracker = nullptr;

struct HookSite : IObjectWithSite
{
    LONG m_ref = 1;
    IUnknown* m_site = nullptr;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IObjectWithSite))
        {
            *ppv = static_cast<IObjectWithSite*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG r = InterlockedDecrement(&m_ref);
        if (r == 0) { if (m_site) m_site->Release(); delete this; }
        return r;
    }

    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* pUnkSite) override
    {
        LogMsg(L"SetSite called!");
        if (m_site) m_site->Release();
        m_site = pUnkSite;
        if (m_site)
        {
            m_site->AddRef();
            IVisualTreeService3* service = nullptr;
            if (SUCCEEDED(m_site->QueryInterface(__uuidof(IVisualTreeService3), (void**)&service)) && service)
            {
                LogMsg(L"IVisualTreeService3 OK, Advising...");
                if (!g_tracker)
                {
                    g_tracker = new VisualTreeTracker();
                    g_tracker->m_service = service;
                }
                HRESULT hr = service->AdviseVisualTreeChange(g_tracker);
                LogMsg(L"AdviseVisualTreeChange HR=" + std::to_wstring(hr));
            }
            else
            {
                LogMsg(L"IVisualTreeService3 olishda xato!");
            }
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetSite(REFIID riid, void** ppvSite) override
    {
        return m_site ? m_site->QueryInterface(riid, ppvSite) : E_FAIL;
    }
};

struct HookFactory : IClassFactory
{
    LONG m_ref = 1;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IClassFactory))
        {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&m_ref); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = InterlockedDecrement(&m_ref); if (r == 0) delete this; return r; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppvObject) override
    {
        LogMsg(L"HookFactory::CreateInstance called!");
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        auto site = new HookSite();
        HRESULT hr = site->QueryInterface(riid, ppvObject);
        site->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) override { return S_OK; }
};

// MUHIM: combaseapi.h (windows.h orqali) bu ikki funksiyani allaqachon
// STDAPI (= extern "C" HRESULT __stdcall, dllexport'siz) sifatida e'lon
// qilgan. Agar shu yerda yana qo'lda "__declspec(dllexport)" bilan
// e'lon qilsak, "redefinition; different linkage" (C2375) xatosi
// chiqadi. Shuning uchun aynan shu SDK makrosi - STDAPI - ishlatiladi,
// export esa GlassHook.def fayli orqali (linker /DEF: bilan) qilinadi.
STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv)
{
    LogMsg(L"DllGetClassObject called!");
    if (rclsid == CLSID_GlassHook)
    {
        auto factory = new HookFactory();
        HRESULT hr = factory->QueryInterface(riid, ppv);
        factory->Release();
        return hr;
    }
    return CLASS_E_CLASSNOTAVAILABLE;
}

STDAPI DllCanUnloadNow()
{
    return S_FALSE;
}

void StartXamlHookInExplorer()
{
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    LogMsg(L"StartXamlHook PID=" + std::to_wstring(GetCurrentProcessId()) + L" CoInit HR=" + std::to_wstring(hrCo));

    wchar_t modPath[MAX_PATH] = { 0 };
    HMODULE hMod = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&StartXamlHookInExplorer), &hMod);
    GetModuleFileNameW(hMod, modPath, MAX_PATH);
    LogMsg(L"Module (DLL bo'lishi kerak): " + std::wstring(modPath));

    using pfnInit = HRESULT(WINAPI*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, CLSID, LPCWSTR);

    // Diagnostika: "Xaml" so'zi bor barcha yuklangan modullarni logga yoz.
    // Windows versiyasiga qarab bu Windows.UI.Xaml.dll yoki
    // Microsoft.UI.Xaml.dll dan boshqa nom bo'lishi ham mumkin -
    // shu bois ikkitasiga qattiq tayanish o'rniga hammasini sinaymiz.
    std::vector<std::wstring> xamlModules = FindLoadedXamlModules();
    LogMsg(L"Topilgan 'xaml' modullar soni: " + std::to_wstring(xamlModules.size()));
    for (auto& m : xamlModules) LogMsg(L"  modul: " + m);

    // Har xil Windows versiyalarida ishlatilgan connection-string
    // variantlari. Birinchi muvaffaqiyatli bo'lgani ishlatiladi.
    const wchar_t* connectionNames[] = {
        L"VisualDiagConnection2",
        L"VisualDiagConnection1",
        L"VisualDiagConnection3",
        L"VisualDiagConnection8.0"
    };

    bool anySucceeded = false;
    for (auto& modName : xamlModules)
    {
        HMODULE hXaml = GetModuleHandleW(modName.c_str());
        if (!hXaml)
        {
            LogMsg(L"  !! GetModuleHandle muvaffaqiyatsiz: " + modName);
            continue;
        }
        auto initFunc = (pfnInit)GetProcAddress(hXaml, "InitializeXamlDiagnosticsEx");
        if (!initFunc)
        {
            LogMsg(L"  !! InitializeXamlDiagnosticsEx topilmadi: " + modName);
            continue;
        }
        for (auto connName : connectionNames)
        {
            HRESULT hr = initFunc(connName, GetCurrentProcessId(), L"", modPath, CLSID_GlassHook, L"");
            LogMsg(L"  Urinish: modul=[" + modName + L"] conn=[" + connName + L"] HR=" + std::to_wstring(hr));
            if (SUCCEEDED(hr))
            {
                anySucceeded = true;
                break;
            }
        }
        if (anySucceeded) break;
    }

    if (!anySucceeded)
    {
        LogMsg(L"OGOHLANTIRISH: Hech qaysi modul/connection kombinatsiyasi ishlamadi. "
               L"Bu Windows build'ida XAML Diagnostics ulanish usuli o'zgargan bo'lishi mumkin.");
    }

    // Thread o'lmasligi kerak, COM tirik turadi
    Sleep(INFINITE);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        wchar_t procName[MAX_PATH] = { 0 };
        GetModuleFileNameW(nullptr, procName, MAX_PATH);
        if (wcsstr(procName, L"explorer.exe") != nullptr)
        {
            DisableThreadLibraryCalls(hModule);
            CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
                StartXamlHookInExplorer();
                return 0;
            }, nullptr, 0, nullptr);
        }
    }
    return TRUE;
}

#else
// ============================================================
// EXE QISMI - UI + Injector
// ============================================================

typedef struct _ACCENT_POLICY {
    int AccentState;
    int AccentFlags;
    int GradientColor;
    int AnimationId;
} ACCENT_POLICY;

typedef struct _WINDOWCOMPOSITIONATTRIBDATA {
    int Attrib;
    void* pvData;
    SIZE_T cbData;
} WINDOWCOMPOSITIONATTRIBDATA;

typedef BOOL(WINAPI* pfnSetWindowCompositionAttribute)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

void MakeTaskbarTransparentFallback()
{
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!taskbar) return;
    HMODULE hUser = GetModuleHandleW(L"user32.dll");
    auto SetWindowCompositionAttribute = (pfnSetWindowCompositionAttribute)GetProcAddress(hUser, "SetWindowCompositionAttribute");
    if (!SetWindowCompositionAttribute) return;

    ACCENT_POLICY accent = {};
    accent.AccentState = 2; // ACCENT_ENABLE_TRANSPARENTGRADIENT
    accent.GradientColor = 0;
    WINDOWCOMPOSITIONATTRIBDATA data = {};
    data.Attrib = 19; // WCA_ACCENT_POLICY
    data.pvData = &accent;
    data.cbData = sizeof(accent);
    SetWindowCompositionAttribute(taskbar, &data);
    LogMsg(L"Fallback: SetWindowCompositionAttribute TRANSPARENT qo'llanildi");
}

// ============================================================
// MUZ OYNA (FROST GLASS) EFFEKTI
// ============================================================
// G'oya: shaffof qilingan taskbar fon joyini statik rasm bilan
// to'ldirmaymiz. Buning o'rniga:
//   1) Ekranning aynan taskbar turgan joyidagi piksellarni
//      real vaqtda o'qib olamiz (BitBlt orqali capture)
//   2) 3 bosqichli box-blur bilan Gaussian'ga o'xshash xira qilamiz
//      (frost/muzlagan ko'rinish)
//   3) Har bir pikselni sinus funksiyalar asosida biroz "bukib"
//      (refraction/lens distortion) chinakam muz/shisha orqali
//      qarashdek optik buzilish hosil qilamiz
//   4) Ustiga oq-ko'kish muz rangini, harakatlanuvchi yaltiroq
//      chiziqni (sheen) va mayda muz zarralarini qo'shamiz
//   5) Natijani alohida, taskbar ostidagi "layered window"ga
//      ~15 FPS bilan qayta chizib turamiz (animatsiyali oqim)
// Bu qatlam WS_EX_TRANSPARENT bilan yaratiladi - sichqoncha
// kliklari uning ostidan/ustidan to'g'ridan-to'g'ri o'tib, haqiqiy
// taskbar tugmalariga tegadi (effekt faqat vizual).
// ============================================================

static HINSTANCE g_hInstance = nullptr;
static HWND g_hGlassOverlay = nullptr;
static const UINT_PTR GLASS_TIMER_ID = 1;
static float g_glassPhase = 0.0f;

RECT GetPrimaryTaskbarRect()
{
    RECT r = {};
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (tb) GetWindowRect(tb, &r);
    return r;
}

// Bitta o'q bo'yicha (gorizontal yoki vertikal) sliding-window box
// blur - radius qancha katta bo'lsa ham tezlik O(w*h) bo'lib qoladi,
// shu bois taskbar kengligida ham real vaqtda ishlayveradi.
void BoxBlurPass(const BYTE* src, BYTE* dst, int w, int h, int radius, bool horizontal)
{
    const int stride = w * 4;
    const int count = radius * 2 + 1;

    if (horizontal)
    {
        for (int y = 0; y < h; y++)
        {
            const BYTE* row = src + (size_t)y * stride;
            BYTE* outRow = dst + (size_t)y * stride;
            long sumB = 0, sumG = 0, sumR = 0, sumA = 0;
            for (int x = -radius; x <= radius; x++)
            {
                int xx = x < 0 ? 0 : (x >= w ? w - 1 : x);
                const BYTE* p = row + xx * 4;
                sumB += p[0]; sumG += p[1]; sumR += p[2]; sumA += p[3];
            }
            for (int x = 0; x < w; x++)
            {
                BYTE* o = outRow + x * 4;
                o[0] = (BYTE)(sumB / count); o[1] = (BYTE)(sumG / count);
                o[2] = (BYTE)(sumR / count); o[3] = (BYTE)(sumA / count);

                int xOut = x - radius; xOut = xOut < 0 ? 0 : xOut;
                int xIn = x + radius + 1; xIn = xIn >= w ? w - 1 : xIn;
                const BYTE* pOut = row + xOut * 4;
                const BYTE* pIn = row + xIn * 4;
                sumB += pIn[0] - pOut[0]; sumG += pIn[1] - pOut[1];
                sumR += pIn[2] - pOut[2]; sumA += pIn[3] - pOut[3];
            }
        }
    }
    else
    {
        for (int x = 0; x < w; x++)
        {
            long sumB = 0, sumG = 0, sumR = 0, sumA = 0;
            for (int y = -radius; y <= radius; y++)
            {
                int yy = y < 0 ? 0 : (y >= h ? h - 1 : y);
                const BYTE* p = src + (size_t)yy * stride + x * 4;
                sumB += p[0]; sumG += p[1]; sumR += p[2]; sumA += p[3];
            }
            for (int y = 0; y < h; y++)
            {
                BYTE* o = dst + (size_t)y * stride + x * 4;
                o[0] = (BYTE)(sumB / count); o[1] = (BYTE)(sumG / count);
                o[2] = (BYTE)(sumR / count); o[3] = (BYTE)(sumA / count);

                int yOut = y - radius; yOut = yOut < 0 ? 0 : yOut;
                int yIn = y + radius + 1; yIn = yIn >= h ? h - 1 : yIn;
                const BYTE* pOut = src + (size_t)yOut * stride + x * 4;
                const BYTE* pIn = src + (size_t)yIn * stride + x * 4;
                sumB += pIn[0] - pOut[0]; sumG += pIn[1] - pOut[1];
                sumR += pIn[2] - pOut[2]; sumA += pIn[3] - pOut[3];
            }
        }
    }
}

void RenderGlassOverlay()
{
    if (!g_hGlassOverlay) return;
    RECT rect = GetPrimaryTaskbarRect();
    int w = rect.right - rect.left;
    int h = rect.bottom - rect.top;
    if (w <= 0 || h <= 0) return;

    HDC screenDC = GetDC(nullptr);
    HDC memDC = CreateCompatibleDC(screenDC);

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pBits = nullptr;
    HBITMAP hBmp = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &pBits, nullptr, 0);
    if (!hBmp) { DeleteDC(memDC); ReleaseDC(nullptr, screenDC); return; }
    HGDIOBJ oldBmp = SelectObject(memDC, hBmp);

    // 1) Taskbar ortidagi ekran qismini capture qilamiz
    BitBlt(memDC, 0, 0, w, h, screenDC, rect.left, rect.top, SRCCOPY);

    std::vector<BYTE> buf((BYTE*)pBits, (BYTE*)pBits + (size_t)w * h * 4);
    std::vector<BYTE> tmp(buf.size());

    // 2) Kuchliroq box-blur - asl tasvirni yaxshi "frostlab" yuboradi
    //    (muz orqali hech narsa aniq ko'rinmasligi kerak)
    const int radius = 9;
    BoxBlurPass(buf.data(), tmp.data(), w, h, radius, true);
    BoxBlurPass(tmp.data(), buf.data(), w, h, radius, false);
    BoxBlurPass(buf.data(), tmp.data(), w, h, radius, true);
    BoxBlurPass(tmp.data(), buf.data(), w, h, radius, false);

    // 3)+4) MUZ QIRRALARI (facet) orqali distorsiya + sovuq ton + zarralar.
    // Haqiqiy muz/buzilgan shisha silliq to'lqin emas - har bir mayda
    // qirra boshqa burchakda yorug'likni sindiradi. Shu uchun ekranni
    // kichik "cell" (qirra)larga bo'lib, har bir qirra ichida BARQAROR
    // (lekin bir-biridan farqli) tasodifiy siljish bilan sample olamiz -
    // natija silliq blur emas, g'adir-budir, mozaikasimon "frost" bo'ladi.
    g_glassPhase += 0.015f;
    const int cell = 9; // qirra o'lchami (piksel) - kichikroq=mayinroq muz
    for (int y = 0; y < h; y++)
    {
        int cy = y / cell;
        for (int x = 0; x < w; x++)
        {
            int cx = x / cell;

            // har bir qirra uchun barqaror tasodifiy yo'nalish (hash)
            unsigned int ch = (unsigned)(cx * 92837111u + cy * 689287499u);
            ch = (ch ^ (ch >> 15)) * 2246822519u;
            ch ^= (ch >> 13);
            float rx = ((ch & 0xFFFFu) / 65535.0f) * 2.0f - 1.0f;
            float ry = (((ch >> 16) & 0xFFFFu) / 65535.0f) * 2.0f - 1.0f;

            // sekin "muzning o'zi harakatlanayotgandek" mikro-animatsiya
            float dx = rx * 8.0f + sinf(g_glassPhase + cx * 0.4f) * 1.2f;
            float dy = ry * 8.0f + cosf(g_glassPhase + cy * 0.4f) * 1.2f;

            int sx = x + (int)dx; sx = sx < 0 ? 0 : (sx >= w ? w - 1 : sx);
            int sy = y + (int)dy; sy = sy < 0 ? 0 : (sy >= h ? h - 1 : sy);
            const BYTE* src = buf.data() + ((size_t)sy * w + sx) * 4;
            BYTE* dstp = (BYTE*)pBits + ((size_t)y * w + x) * 4;

            // rangni deyarli monoxromga yaqinlashtirib, keyin kuchli
            // sovuq oq-ko'k ton bilan aralashtiramiz (haqiqiy muz rangsiz
            // bo'lmaydi - u deyarli oq-ko'k va ozgina shaffof bo'ladi)
            float lum = (src[0] * 0.3f + src[1] * 0.59f + src[2] * 0.11f);
            float b = src[0] * 0.35f + lum * 0.25f + 255.0f * 0.40f;
            float g = src[1] * 0.40f + lum * 0.25f + 255.0f * 0.35f;
            float r = src[2] * 0.45f + lum * 0.25f + 255.0f * 0.28f;

            // qirra chegarasi - muz yuzasidagi nozik "yoriq/qirra"
            // chizig'ini ko'rsatadi, aynan shu narsa "shunchaki blur"
            // emas, "muz" ekanini ko'zga tashlaydi
            bool edge = (x % cell == 0) || (y % cell == 0);
            if (edge) { b += 22.0f; g += 22.0f; r += 22.0f; }

            // diagonal, sekin harakatlanuvchi yaltiroq chiziq (muz ustidagi yorug'lik)
            float band = sinf((x - y * 0.4f) * 0.02f + g_glassPhase * 2.0f);
            if (band > 0.88f)
            {
                float sheen = (band - 0.88f) / 0.12f * 35.0f;
                b += sheen; g += sheen; r += sheen;
            }

            // yirikroq va yorqinroq muz zarralari (frost speckle)
            unsigned int hsh = (unsigned)(x * 374761393u + y * 668265263u);
            hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
            hsh ^= (hsh >> 16);
            if ((hsh % 900u) == 0u) { b += 70.0f; g += 70.0f; r += 70.0f; }

            dstp[0] = (BYTE)(b < 0 ? 0 : (b > 255 ? 255 : b));
            dstp[1] = (BYTE)(g < 0 ? 0 : (g > 255 ? 255 : g));
            dstp[2] = (BYTE)(r < 0 ? 0 : (r > 255 ? 255 : r));
            dstp[3] = 255;
        }
    }

    // 5) Natijani taskbar ustidagi joyga (aslida ostidagi qatlamga) chizamiz
    POINT ptSrc = { 0, 0 };
    POINT ptDst = { rect.left, rect.top };
    SIZE size = { w, h };
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g_hGlassOverlay, screenDC, &ptDst, &size, memDC, &ptSrc, 0, &blend, ULW_ALPHA);

    SelectObject(memDC, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(memDC);
    ReleaseDC(nullptr, screenDC);
}

LRESULT CALLBACK GlassOverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_TIMER) { RenderGlassOverlay(); return 0; }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void CreateGlassOverlay()
{
    if (g_hGlassOverlay) return; // allaqachon ishga tushirilgan

    static bool classRegistered = false;
    if (!classRegistered)
    {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = GlassOverlayProc;
        wc.hInstance = g_hInstance;
        wc.lpszClassName = L"GlassFrostOverlay";
        RegisterClassW(&wc);
        classRegistered = true;
    }

    RECT rect = GetPrimaryTaskbarRect();
    if (rect.right <= rect.left) return; // taskbar topilmadi

    g_hGlassOverlay = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"GlassFrostOverlay", L"", WS_POPUP,
        rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
        nullptr, nullptr, g_hInstance, nullptr);
    if (!g_hGlassOverlay) return;

    // Qatlamni Shell_TrayWnd'ning DARHOL OSTIGA qo'yamiz - shunda
    // taskbar ikonkalari/tugmalari har doim uning ustida ko'rinadi,
    // faqat shaffof bo'lgan fon joylardangina muz effekti ko'rinadi.
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (tb) SetWindowPos(g_hGlassOverlay, tb, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

    ShowWindow(g_hGlassOverlay, SW_SHOWNOACTIVATE);
    SetTimer(g_hGlassOverlay, GLASS_TIMER_ID, 66, nullptr); // ~15 FPS
    RenderGlassOverlay();
    LogMsg(L"Glass overlay yaratildi va ishga tushdi.");
}

void DestroyGlassOverlay()
{
    if (g_hGlassOverlay)
    {
        KillTimer(g_hGlassOverlay, GLASS_TIMER_ID);
        DestroyWindow(g_hGlassOverlay);
        g_hGlassOverlay = nullptr;
    }
}

// Diagnostika: explorer.exe (boshqa process) ichidagi "Xaml" nomli
// modullarni, DLL hali inject qilinmasdan turib, EXE tomonidan
// oldindan tekshirib ko'rish (xatoni ertaroq aniqlash uchun).
void LogRemoteXamlModules(DWORD pid)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE)
    {
        LogMsg(L"[EXE] explorer modullarini ko'rishda xato, GLE=" + std::to_wstring(GetLastError()));
        return;
    }
    MODULEENTRY32W me = { sizeof(me) };
    int count = 0;
    if (Module32FirstW(snap, &me))
    {
        do
        {
            std::wstring name = me.szModule;
            if (ContainsNoCase(name, L"xaml"))
            {
                LogMsg(L"[EXE] explorer'da topilgan xaml modul: " + name);
                count++;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    LogMsg(L"[EXE] jami topilgan xaml modullar: " + std::to_wstring(count));
}

void ApplyZeroOpacity()
{
    DeleteFileW(L"C:\\Users\\Public\\glass_log.txt");
    LogMsg(L"ApplyZeroOpacity clicked.");

    wchar_t exePath[MAX_PATH] = { 0 };
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring exeDir = exePath;
    size_t slash = exeDir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) exeDir = exeDir.substr(0, slash + 1);
    std::wstring dllPath = exeDir + L"GlassHook.dll";
    LogMsg(L"DLL path: " + dllPath);

    if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        MessageBoxW(nullptr, L"GlassHook.dll topilmadi!\nEXE bilan bir papkada turishi kerak.\nAvval DLL ni build qil (GLASS_HOOK_DLL bilan).", L"Xatolik", MB_OK | MB_ICONERROR);
        return;
    }

    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD targetPid = 0;
    if (taskbar)
    {
        GetWindowThreadProcessId(taskbar, &targetPid);
        LogMsg(L"Shell_TrayWnd PID=" + std::to_wstring(targetPid));
    }
    if (!targetPid)
    {
        MessageBoxW(nullptr, L"Shell_TrayWnd topilmadi!", L"Xatolik", MB_OK | MB_ICONERROR);
        return;
    }

    LogRemoteXamlModules(targetPid);
    // ESLATMA: avval shu yerda MakeTaskbarTransparentFallback() ham
    // chaqirilar edi. Lekin u Windows 10'ning eski
    // SetWindowCompositionAttribute(ACCENT_ENABLE_TRANSPARENTGRADIENT)
    // API'siga tayanadi, va Windows 11'da bu butun taskbar ustiga
    // tekis accent rangini bosib, XAML hook muvaffaqiyatli yashirgan
    // ikonka/soat/wifi'ni ham ko'rinmas qilib qo'yadi. Asosiy XAML
    // hook o'zi yetarli ishlagani uchun (log shuni tasdiqlaydi) bu
    // zaxira usul olib tashlandi.

    HANDLE hProc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, targetPid);
    if (!hProc)
    {
        MessageBoxW(nullptr, L"OpenProcess rad etildi! Admin sifatida ishga tushir.", L"Xatolik", MB_OK | MB_ICONERROR);
        return;
    }

    size_t size = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remoteMem = VirtualAllocEx(hProc, nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteMem) { CloseHandle(hProc); return; }
    WriteProcessMemory(hProc, remoteMem, dllPath.c_str(), size, nullptr);

    auto loadLib = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, loadLib, remoteMem, 0, nullptr);
    if (hThread)
    {
        WaitForSingleObject(hThread, 5000);
        DWORD exitCode = 0;
        GetExitCodeThread(hThread, &exitCode);
        LogMsg(L"LoadLibraryW exit code: " + std::to_wstring(exitCode));
        CloseHandle(hThread);
    }
    VirtualFreeEx(hProc, remoteMem, 0, MEM_RELEASE);
    CloseHandle(hProc);

    // XAML fon elementlari yashirilgandan so'ng, aynan o'sha shaffof
    // joyga muz-oyna (frost glass) effektini chiza boshlaymiz.
    CreateGlassOverlay();

    MessageBoxW(nullptr, L"Hook yuborildi!\nLog: C:\\Users\\Public\\glass_log.txt\n\nBir necha soniyadan keyin log faylni oching - u yerda qaysi modul/connection ishlagani (yoki hech qaysisi ishlamagani) yozilgan bo'ladi.", L"GlassTaskbar", MB_OK | MB_ICONINFORMATION);
}

void RestartExplorer()
{
    DestroyGlassOverlay();
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    wchar_t cmdKill[] = L"taskkill.exe /f /im explorer.exe";
    if (CreateProcessW(nullptr, cmdKill, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        WaitForSingleObject(pi.hProcess, 3000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_CREATE:
        CreateWindowW(L"BUTTON", L"Mutlaq 0 Opacity (Yoqish)", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
            30, 25, 240, 40, hwnd, (HMENU)1, nullptr, nullptr);
        CreateWindowW(L"BUTTON", L"Asl holatga qaytarish", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
            30, 80, 240, 35, hwnd, (HMENU)2, nullptr, nullptr);
        break;
    case WM_COMMAND:
        if (LOWORD(wParam) == 1) ApplyZeroOpacity();
        if (LOWORD(wParam) == 2) RestartExplorer();
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow)
{
    g_hInstance = hInstance;
    WNDCLASSW wc = {};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"GlassTaskbarSingle";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);

    HWND hwnd = CreateWindowExW(0, L"GlassTaskbarSingle", L"GlassTaskbar",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 315, 175, nullptr, nullptr, hInstance, nullptr);

    ShowWindow(hwnd, nCmdShow);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

#endif
