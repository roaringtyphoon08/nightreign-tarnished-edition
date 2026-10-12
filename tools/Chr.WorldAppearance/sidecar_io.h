#pragma once
#include <windows.h>
#include <string>

namespace chr::sidecar {
inline bool Plain(const std::wstring& path) {
    if(path.empty())return false;
    auto current=path;
    for(;;){
        DWORD a=GetFileAttributesW(current.c_str());
        if(a!=INVALID_FILE_ATTRIBUTES&&(a&FILE_ATTRIBUTE_REPARSE_POINT))return false;
        if(a==INVALID_FILE_ATTRIBUTES&&GetLastError()!=ERROR_FILE_NOT_FOUND&&GetLastError()!=ERROR_PATH_NOT_FOUND)return false;
        auto end=current.find_last_of(L"\\/");if(end==std::wstring::npos||end<=2)break;current.resize(end);
    }
    return true;
}
inline bool Read(const wchar_t* path,std::string& output,DWORD limit) noexcept {
    output.clear();HANDLE file=INVALID_HANDLE_VALUE;
    try {
        if(!path||!Plain(path))return false;
        file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(file==INVALID_HANDLE_VALUE)return false;
        BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER size{};
        bool ok=GetFileInformationByHandle(file,&info)&&!(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))&&GetFileSizeEx(file,&size)&&size.QuadPart>0&&size.QuadPart<=limit;
        if(ok){output.resize(static_cast<size_t>(size.QuadPart));DWORD count=0;ok=ReadFile(file,output.data(),static_cast<DWORD>(output.size()),&count,nullptr)&&count==output.size();}
        CloseHandle(file);file=INVALID_HANDLE_VALUE;if(!ok)output.clear();return ok;
    }catch(...){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);output.clear();return false;}
}
inline bool Write(const wchar_t* path,const std::string& text,DWORD limit) noexcept {
    HANDLE file=INVALID_HANDLE_VALUE;std::wstring temporary;bool owned=false;
    try {
        if(!path||text.empty()||text.size()>limit||!Plain(path))return false;
        static volatile LONG sequence=0;
        for(int attempt=0;attempt<16;++attempt){
            temporary=std::wstring(path)+L".tmp-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(static_cast<unsigned long>(InterlockedIncrement(&sequence)));
            file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            if(file!=INVALID_HANDLE_VALUE){owned=true;break;}
            if(GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
        }
        if(!owned)return false;
        DWORD count=0;bool ok=WriteFile(file,text.data(),static_cast<DWORD>(text.size()),&count,nullptr)&&count==text.size()&&FlushFileBuffers(file);
        ok=CloseHandle(file)&&ok;file=INVALID_HANDLE_VALUE;
        ok=ok&&Plain(path)&&MoveFileExW(temporary.c_str(),path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
        if(!ok)DeleteFileW(temporary.c_str());return ok;
    }catch(...){if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);if(owned)DeleteFileW(temporary.c_str());return false;}
}
}
