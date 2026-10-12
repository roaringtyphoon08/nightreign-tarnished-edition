#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <cmath>
#include "facial_rest_pose.h"
namespace chr_face_source { inline std::uint8_t kReferenceFaceBytes[288]{}; }
namespace chr::world::facepose::reference {
constexpr uint32_t HeadIndex=79,CompactCount=181,TotalCount=491;
inline Reference Bones[]{
    {80,79,u"R_eyeA",{}},{81,79,u"L_eyeA",{}},{82,79,u"R_eyeB",{}},
    {83,79,u"L_eyeB",{}},{84,79,u"Jaw",{}},{85,84,u"Lips_Lower",{}}
};
}
namespace chr::release {
inline std::array<uint8_t,288> WarriorFace{};
// Loaded once before hooks. No save or captured appearance is read.
inline bool LoadAppearanceReference(const wchar_t* path) noexcept {
    HANDLE f=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(f==INVALID_HANDLE_VALUE)return false;
    BY_HANDLE_FILE_INFORMATION info{};LARGE_INTEGER size{};std::array<uint8_t,360> bytes{};DWORD count=0;
    const bool read=GetFileInformationByHandle(f,&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&GetFileSizeEx(f,&size)&&size.QuadPart==360&&ReadFile(f,bytes.data(),360,&count,nullptr)&&count==360;
    CloseHandle(f);if(!read)return false;
    BCRYPT_ALG_HANDLE alg=nullptr;BCRYPT_HASH_HANDLE hash=nullptr;uint8_t digest[32]{};
    bool ok=BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0;
    if(ok)ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0;
    if(ok)ok=BCryptHashData(hash,bytes.data(),360,0)>=0;
    if(ok)ok=BCryptFinishHash(hash,digest,32,0)>=0;
    if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);
    constexpr char expected[]="d077d4d730791992bccfe7919edf7999e2565065577e3ac2b1f8ea6d17a9d6ee";
    constexpr char digits[]="0123456789abcdef";
    for(size_t i=0;i<32&&ok;++i)ok=expected[i*2]==digits[digest[i]>>4]&&expected[i*2+1]==digits[digest[i]&15];
    if(!ok)return false;
    float values[18]{};memcpy(values,bytes.data()+288,sizeof(values));
    for(float value:values)if(!std::isfinite(value))return false;
    memcpy(chr_face_source::kReferenceFaceBytes,bytes.data(),288);memcpy(WarriorFace.data(),bytes.data(),288);
    for(size_t i=0;i<6;++i)memcpy(chr::world::facepose::reference::Bones[i].local,values+i*3,12);
    return true;
}
}
