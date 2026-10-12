#pragma once
// Read and write single event flags in the running game, using the game's own flag-storage layout.
//
// The flag manager (global at image+0x3c115a8) holds a map from "block" (flag / divisor) to a bit array; the engine's reader at
// image+0x60ce40 is the reference this reproduces. The reader's first bytes are verified before use, so an unexpected executable
// disables the whole feature instead of touching memory.
#include <cstddef>
#include <cstdint>
#include <cstring>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <intrin.h>

namespace chr::world::flags {

// Finds the byte holding a flag; returns nullptr when the layout is unexpected or the block is not loaded.
inline volatile uint8_t* FlagByte(uintptr_t base, uint32_t flag, uint8_t& mask) noexcept {
    if(!base)return nullptr;
    __try {
        static constexpr uint8_t prologue[12]{0x44,0x8b,0x41,0x1c,0x44,0x8b,0xda,0x33,0xd2,0x41,0x8b,0xc3};
        if(std::memcmp(reinterpret_cast<const void*>(base+0x60ce40),prologue,sizeof prologue))return nullptr;
        const auto manager=*reinterpret_cast<const volatile uintptr_t*>(base+0x3c115a8);if(!manager)return nullptr;
        const uint32_t divisor=*reinterpret_cast<const volatile uint32_t*>(manager+0x1c);if(!divisor)return nullptr;
        const uint32_t block=flag/divisor,remainder=flag-block*divisor;
        const auto header=*reinterpret_cast<const volatile uintptr_t*>(manager+0x38);if(!header)return nullptr;
        auto node=*reinterpret_cast<const volatile uintptr_t*>(header+8);auto best=header;
        for(int guard=0;guard<256&&node&&!*reinterpret_cast<const volatile uint8_t*>(node+0x19);++guard){
            if(*reinterpret_cast<const volatile uint32_t*>(node+0x20)>=block){best=node;node=*reinterpret_cast<const volatile uintptr_t*>(node);}
            else node=*reinterpret_cast<const volatile uintptr_t*>(node+0x10);
        }
        if(best==header||*reinterpret_cast<const volatile uint8_t*>(best+0x19)||block<*reinterpret_cast<const volatile uint32_t*>(best+0x20))return nullptr;
        uintptr_t data=0;const auto kind=*reinterpret_cast<const volatile uint32_t*>(best+0x28);
        if(kind==1)data=static_cast<uintptr_t>(*reinterpret_cast<const volatile uint32_t*>(best+0x30))*(*reinterpret_cast<const volatile uint32_t*>(manager+0x20))+*reinterpret_cast<const volatile uintptr_t*>(manager+0x28);
        else if(kind==2)data=*reinterpret_cast<const volatile uintptr_t*>(best+0x30);
        if(!data)return nullptr;
        mask=static_cast<uint8_t>(1u<<(7-(remainder&7)));
        return reinterpret_cast<volatile uint8_t*>(data+(remainder>>3));
    }__except(EXCEPTION_EXECUTE_HANDLER){return nullptr;}
}

// ok is false when the flag could not be located; the value is then false.
inline bool Read(uintptr_t base, uint32_t flag, bool& ok) noexcept {
    uint8_t mask=0;const auto* byte=FlagByte(base,flag,mask);ok=byte!=nullptr;
    if(!byte)return false;
    __try {return (*byte&mask)!=0;}__except(EXCEPTION_EXECUTE_HANDLER){ok=false;return false;}
}

inline bool Write(uintptr_t base, uint32_t flag, bool value) noexcept {
    uint8_t mask=0;auto* byte=FlagByte(base,flag,mask);
    if(!byte)return false;
    __try {
        if(value)_InterlockedOr8(reinterpret_cast<volatile char*>(byte),static_cast<char>(mask));
        else _InterlockedAnd8(reinterpret_cast<volatile char*>(byte),static_cast<char>(~mask));
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

}  // namespace chr::world::flags
