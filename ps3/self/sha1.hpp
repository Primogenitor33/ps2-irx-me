// SHA-1 and HMAC-SHA1, for the per-section hashes a SELF carries. Our own code. Not for security here; the format needs it.
#pragma once
#include <cstdint>
#include <cstring>

namespace selfcrypt {
using u8 = std::uint8_t; using u32 = std::uint32_t; using u64 = std::uint64_t;

class Sha1 {
	u32 h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
	u64 total = 0;
	u8 buf[64]; u32 have = 0;
	static u32 rol(u32 v, int n) { return v << n | v >> (32 - n); }
	void block(const u8 *p)
	{
		u32 w[80];
		for (int i = 0; i < 16; i++) w[i] = u32(p[4*i])<<24 | u32(p[4*i+1])<<16 | u32(p[4*i+2])<<8 | p[4*i+3];
		for (int i = 16; i < 80; i++) w[i] = rol(w[i-3]^w[i-8]^w[i-14]^w[i-16], 1);
		u32 a=h[0],b=h[1],c=h[2],d=h[3],e=h[4];
		for (int i = 0; i < 80; i++) {
			u32 f, k;
			if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
			else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
			else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
			else { f = b ^ c ^ d; k = 0xCA62C1D6; }
			const u32 t = rol(a,5) + f + e + k + w[i]; e=d; d=c; c=rol(b,30); b=a; a=t;
		}
		h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e;
	}
public:
	void add(const u8 *p, u32 n)
	{
		total += n;
		while (n) {
			const u32 take = 64 - have < n ? 64 - have : n;
			std::memcpy(buf + have, p, take); have += take; p += take; n -= take;
			if (have == 64) { block(buf); have = 0; }
		}
	}
	void done(u8 out[20])
	{
		const u64 bits = total * 8;
		const u8 one = 0x80; add(&one, 1);
		const u8 zero = 0; while (have != 56) add(&zero, 1);
		u8 len[8]; for (int i = 0; i < 8; i++) len[i] = u8(bits >> (56 - 8*i)); add(len, 8);
		for (int i = 0; i < 5; i++) { out[4*i]=u8(h[i]>>24); out[4*i+1]=u8(h[i]>>16); out[4*i+2]=u8(h[i]>>8); out[4*i+3]=u8(h[i]); }
	}
};

inline void hmac_sha1(const u8 *key, u32 klen, const u8 *msg, u32 mlen, u8 out[20])
{
	u8 k[64] = {};
	if (klen > 64) { Sha1 s; s.add(key, klen); s.done(k); } else std::memcpy(k, key, klen);
	u8 ipad[64], opad[64];
	for (int i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5C; }
	u8 inner[20]; { Sha1 s; s.add(ipad, 64); s.add(msg, mlen); s.done(inner); }
	{ Sha1 s; s.add(opad, 64); s.add(inner, 20); s.done(out); }
}
}
