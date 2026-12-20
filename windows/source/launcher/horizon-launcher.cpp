#define UNICODE
#define _UNICODE
#include <windows.h>
#include <string>

// The public entry point has no account, GPU, developer path or shell window.
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR commandLine,int) {
    wchar_t path[32768]{};
    const DWORD length=GetModuleFileNameW(nullptr,path,32768);
    if(!length || length>=32768)return 1;
    std::wstring root(path,length);
    root.resize(root.find_last_of(L"\\/"));
    const std::wstring directory=root+L"\\app";
    const std::wstring binary=directory+L"\\GapMiner-Horizon.exe";
    if(GetFileAttributesW(binary.c_str())==INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(nullptr,L"Extract the entire Horizon folder before starting Horizon.exe. The app folder is missing.",L"Horizon",MB_OK|MB_ICONERROR);
        return 2;
    }
    std::wstring arguments=L"\""+binary+L"\"";
    if(commandLine && *commandLine) arguments+=L" "+std::wstring(commandLine);
    // The child must resolve the bundled Windows Qt plugin before its first
    // QApplication, even when another application polluted the parent shell.
    SetEnvironmentVariableW(L"QT_PLUGIN_PATH",directory.c_str());
    SetEnvironmentVariableW(L"QT_QPA_PLATFORM_PLUGIN_PATH",(directory+L"\\platforms").c_str());
    SetEnvironmentVariableW(L"QT_QPA_PLATFORM",L"windows");
    STARTUPINFOW startup{};startup.cb=sizeof(startup);
    PROCESS_INFORMATION process{};
    if(!CreateProcessW(binary.c_str(),arguments.data(),nullptr,nullptr,FALSE,0,nullptr,directory.c_str(),&startup,&process)) {
        MessageBoxW(nullptr,L"Horizon could not start. Keep Horizon.exe together with the complete app folder.",L"Horizon",MB_OK|MB_ICONERROR);
        return 3;
    }
    CloseHandle(process.hThread);CloseHandle(process.hProcess);
    return 0;
}
