#pragma once
#include <cstdint>
enum GamePadButtons : uint32_t {
    None=0,Left=1,Up=2,Right=4,Down=8,Square=16,Triangle=32,Circle=64,Cross=128,
    Option=256,L1=1024,R1=2048,L2=4096,R2=8192,L3=16384,R3=32768,TouchPad=262144
};
struct GamePadData {
    bool Skip=false;
    GamePadButtons Buttons{None};
    GamePadButtons ButtonsPrev{None};
    GamePadButtons ButtonsDown{None};
    GamePadButtons ButtonsUp{None};
    float AnalogLeftX{},AnalogLeftY{},AnalogRightX{},AnalogRightY{};
};
typedef void* MonoObject;
typedef void* MonoClass;
typedef void* MonoDomain;
typedef void* MonoString;

