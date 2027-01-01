#include <windows.h>

#include <wrl.h>

#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>

#include <thread>

#include "host.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT Job = WM_APP + 1, Finished = WM_APP + 2;

HWND window;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> view;
std::string site;
int overdue = host::Patience;

std::wstring wide(std::string_view text)
{
    std::wstring out(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), int(out.size()));
    return out;
}

std::string narrow(std::wstring_view text)
{
    std::string out(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), int(out.size()), nullptr, nullptr);
    return out;
}

void settle()
{
    ShowWindow(window, SW_HIDE);
    view->Navigate(wide(site + "/robots.txt").c_str());
    overdue = host::Patience;
}

void forget()
{
    ComPtr<ICoreWebView2_13> newer;
    ComPtr<ICoreWebView2Profile> profile;
    ComPtr<ICoreWebView2Profile2> cleaner;
    const auto done = Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>([](HRESULT) { settle(); return S_OK; });
    view->ExecuteScript(L"localStorage.clear()", nullptr);
    if (FAILED(view.As(&newer)) || FAILED(newer->get_Profile(&profile)) || FAILED(profile.As(&cleaner)) || FAILED(cleaner->ClearBrowsingDataAll(done.Get())))
        settle();
}

void work(const std::string &job)
{
    if (!view)
        return;
    if (job == "show") {
        overdue = 0;
        view->Navigate(wide(site + "/login").c_str());
        ShowWindow(window, SW_SHOWNORMAL);
        SetForegroundWindow(window);
        controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    } else if (job == "forget") {
        forget();
    } else {
        view->ExecuteScript((L"window.pullcord?.(" + wide(job) + L")").c_str(), nullptr);
    }
}

HRESULT hear(ICoreWebView2 *, ICoreWebView2WebMessageReceivedEventArgs *args)
{
    LPWSTR source = nullptr, text = nullptr;
    args->get_Source(&source);
    const bool trusted = source && host::within(site, narrow(source));
    CoTaskMemFree(source);
    if (!trusted || FAILED(args->TryGetWebMessageAsString(&text)))
        return S_OK;
    const auto said = narrow(text);
    CoTaskMemFree(text);
    if (said == "i") {
        settle();
    } else {
        overdue = 0;
        if (!host::say(said))
            PostQuitMessage(0);
    }
    return S_OK;
}

void fit()
{
    RECT area;
    GetClientRect(window, &area);
    if (controller)
        controller->put_Bounds(area);
}

LRESULT CALLBACK handle(HWND self, UINT message, WPARAM first, LPARAM second)
{
    switch (message) {
    case Job: {
        auto *job = reinterpret_cast<std::string *>(second);
        work(*job);
        delete job;
        return 0;
    }
    case Finished:
        PostQuitMessage(0);
        return 0;
    case WM_SIZE:
        fit();
        return 0;
    case WM_CLOSE:
        if (view)
            settle();
        return 0;
    case WM_TIMER:
        if (view && overdue && --overdue == 0) {
            host::say("x");
            settle();
        }
        return 0;
    default:
        return DefWindowProcW(self, message, first, second);
    }
}

HRESULT opened(HRESULT result, ICoreWebView2Controller *made)
{
    if (FAILED(result) || !made) {
        PostQuitMessage(1);
        return S_OK;
    }
    controller = made;
    controller->get_CoreWebView2(&view);
    EventRegistrationToken token;
    view->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(hear).Get(), &token);
    view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                     [](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) { return args->put_Handled(TRUE); })
                                     .Get(),
                                 &token);
    view->AddScriptToExecuteOnDocumentCreated(wide(host::script(site)).c_str(),
                                              Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>([](HRESULT, LPCWSTR) {
                                                  settle();
                                                  std::thread([] {
                                                      host::listen([](std::string line) { PostMessageW(window, Job, 0, LPARAM(new std::string(std::move(line)))); });
                                                      PostMessageW(window, Finished, 0, 0);
                                                  }).detach();
                                                  return S_OK;
                                              }).Get());
    fit();
    return S_OK;
}

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)))
        return 1;
    site = host::site();
    int count = 0;
    LPWSTR *words = CommandLineToArgvW(GetCommandLineW(), &count);
    WNDCLASSW kind{};
    kind.lpfnWndProc = handle;
    kind.hInstance = instance;
    kind.lpszClassName = L"PullcordSession";
    kind.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    kind.hIcon = LoadIconW(instance, L"IDI_ICON1");
    RegisterClassW(&kind);
    const int scale = int(GetDpiForSystem());
    window = CreateWindowExW(0, kind.lpszClassName, L"Sign in to Discord - discord.com", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             MulDiv(900, scale, 96), MulDiv(680, scale, 96), nullptr, nullptr, instance, nullptr);
    SetTimer(window, 1, 1000, nullptr);
    const auto made = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, count > 1 ? words[1] : nullptr, nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT result, ICoreWebView2Environment *environment) {
            if (FAILED(result) || !environment) {
                PostQuitMessage(1);
                return S_OK;
            }
            return environment->CreateCoreWebView2Controller(window, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(opened).Get());
        }).Get());
    if (FAILED(made))
        return 1;
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (controller)
        controller->Close();
    return int(message.wParam);
}
