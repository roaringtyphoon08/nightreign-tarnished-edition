#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include "thumbnail_proof.h"

namespace chr::render::thumbnail {
namespace {
bool Digest(BCRYPT_ALG_HANDLE algorithm,const void* data,std::size_t bytes,ProofDigest& output) noexcept {
    BCRYPT_HASH_HANDLE handle=nullptr;
    bool ok=BCryptCreateHash(algorithm,&handle,nullptr,0,nullptr,0,0)>=0;
    if(ok)ok=BCryptHashData(handle,const_cast<PUCHAR>(static_cast<const UCHAR*>(data)),static_cast<ULONG>(bytes),0)>=0;
    ProofDigest digest{};
    if(ok)ok=BCryptFinishHash(handle,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    if(handle)BCryptDestroyHash(handle);
    if(ok)output=digest;
    return ok;
}
}
bool BuildCpuProofV1(const std::array<std::uint8_t,ProofDraftBytes>& draft,
    const float* coefficients,std::size_t coefficientCount,
    const std::uint8_t* bytes,std::size_t byteCount,
    std::size_t faceBytes,CpuProofV1& output) noexcept {
    if(!coefficients||coefficientCount!=ProofCoefficientCount||!bytes||!faceBytes||
        faceBytes%16||faceBytes>ProofMaximumFaceBytes||byteCount%16||
        byteCount<faceBytes||byteCount>ProofMaximumBundleBytes)return false;
    BCRYPT_ALG_HANDLE algorithm=nullptr;
    if(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    CpuProofV1 value{};
    const bool ok=Digest(algorithm,draft.data(),draft.size(),value.draft)&&
        Digest(algorithm,coefficients,coefficientCount*sizeof(float),value.coefficients)&&
        Digest(algorithm,bytes,faceBytes,value.facePositions)&&Digest(algorithm,bytes,byteCount,value.bundle);
    BCryptCloseAlgorithmProvider(algorithm,0);
    if(!ok)return false;
    value.faceBytes=static_cast<std::uint32_t>(faceBytes);value.bundleBytes=static_cast<std::uint32_t>(byteCount);value.available=true;
    output=value;return true;
}
void ProofHex(const ProofDigest& value,char (&output)[65]) noexcept {
    constexpr char digits[]="0123456789abcdef";
    for(std::size_t i=0;i<value.size();++i){output[2*i]=digits[value[i]>>4];output[2*i+1]=digits[value[i]&15];}
    output[64]=0;
}
} // namespace chr::render::thumbnail
