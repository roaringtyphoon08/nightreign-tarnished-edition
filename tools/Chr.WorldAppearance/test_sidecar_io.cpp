#define WIN32_LEAN_AND_MEAN
#include "sidecar_io.h"
#include <cstdio>
#include <stdexcept>
int main(){
    int checks=0;auto check=[&](bool value){++checks;if(!value)throw std::runtime_error("Sidecar check failed");};
    try{
        const wchar_t* path=L"synthetic-sidecar.txt";std::string text;
        check(GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES);
        check(!chr::sidecar::Read(path,text,256));
        check(chr::sidecar::Write(path,"original",256));
        check(chr::sidecar::Read(path,text,256)&&text=="original");
        check(!chr::sidecar::Read(path,text,3)&&text.empty());
        check(!chr::sidecar::Write(path,std::string(257,'x'),256));
        check(chr::sidecar::Read(path,text,256)&&text=="original");
        check(SetFileAttributesW(path,FILE_ATTRIBUTE_READONLY)!=0);
        check(!chr::sidecar::Write(path,"replacement",256));
        check(chr::sidecar::Read(path,text,256)&&text=="original");
        check(SetFileAttributesW(path,FILE_ATTRIBUTE_NORMAL)!=0);
        HANDLE hold=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        check(hold!=INVALID_HANDLE_VALUE);check(!chr::sidecar::Write(path,"locked",256));CloseHandle(hold);
        check(chr::sidecar::Read(path,text,256)&&text=="original");
        check(chr::sidecar::Write(path,"replacement",256));
        check(chr::sidecar::Read(path,text,256)&&text=="replacement");
        WIN32_FIND_DATAW found{};HANDLE search=FindFirstFileW(L"synthetic-sidecar.txt.tmp-*",&found);
        check(search==INVALID_HANDLE_VALUE);if(search!=INVALID_HANDLE_VALUE)FindClose(search);
        check(DeleteFileW(path)!=0);
        printf("PASS: %d bounded sidecar read/write, lock, readonly and preservation checks\n",checks);return 0;
    }catch(const std::exception& e){fprintf(stderr,"%s after %d checks\n",e.what(),checks);return 1;}
}
