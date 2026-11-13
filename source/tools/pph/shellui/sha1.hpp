#pragma once
/* Minimal SHA1 for homeui_top_nav_patch.cpp source-hash verification
 * Pure C++, no external deps. Based on public domain SHA1 implementation. */
#include <cstdint>
#include <cstring>

class SHA1 {
    uint32_t h[5] = {0x67452301,0xEFCDAB89,0x98BADCFE,0x10325476,0xC3D2E1F0};
    uint64_t bits = 0;
    uint8_t buf[64] {}; uint32_t buf_len = 0;
    static uint32_t rol(uint32_t v,uint32_t n){return(v<<n)|(v>>(32-n));}
    void process(const uint8_t *b){
        uint32_t w[80]; for(int i=0;i<16;i++) w[i]=((uint32_t)b[i*4]<<24)|((uint32_t)b[i*4+1]<<16)|((uint32_t)b[i*4+2]<<8)|b[i*4+3];
        for(int i=16;i<80;i++) w[i]=rol(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
        uint32_t a=h[0],bv=h[1],c=h[2],d=h[3],e=h[4];
        for(int i=0;i<80;i++){uint32_t f,k;
            if(i<20){f=(bv&c)|(~bv&d);k=0x5A827999;}else if(i<40){f=bv^c^d;k=0x6ED9EBA1;}
            else if(i<60){f=(bv&c)|(bv&d)|(c&d);k=0x8F1BBCDC;}else{f=bv^c^d;k=0xCA62C1D6;}
            uint32_t t=rol(a,5)+f+e+k+w[i]; e=d;d=c;c=rol(bv,30);bv=a;a=t;}
        h[0]+=a;h[1]+=bv;h[2]+=c;h[3]+=d;h[4]+=e;
    }
public:
    void update(const uint8_t *data, size_t len){
        bits += len*8;
        while(len>0){size_t n=64-buf_len; if(n>len)n=len; memcpy(buf+buf_len,data,n); buf_len+=n; data+=n; len-=n;
            if(buf_len==64){process(buf);buf_len=0;}}
    }
    void finalize(uint8_t out[20]){
        buf[buf_len++]=0x80;
        if(buf_len>56){while(buf_len<64)buf[buf_len++]=0; process(buf); buf_len=0;}
        while(buf_len<56)buf[buf_len++]=0;
        for(int i=0;i<8;i++)buf[56+i]=(uint8_t)(bits>>((7-i)*8));
        process(buf);
        for(int i=0;i<5;i++){out[i*4]=(h[i]>>24)&0xFF;out[i*4+1]=(h[i]>>16)&0xFF;out[i*4+2]=(h[i]>>8)&0xFF;out[i*4+3]=h[i]&0xFF;}
    }
};
