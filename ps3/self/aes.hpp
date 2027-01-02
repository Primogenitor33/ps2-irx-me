// AES-128 and AES-256 with CBC and CTR, for reading and writing a PS3 SELF. Our own code (the repo is MIT); the SELF
// crypto only needs these two modes. Byte-oriented, no tables beyond the S-box, so it is small and constant in shape.
#pragma once
#include <cstdint>
#include <cstring>

namespace selfcrypt {
using u8 = std::uint8_t; using u32 = std::uint32_t;

class Aes {
	u8 rk[240];                                             // round keys, up to 14+1 rounds * 16
	int rounds = 0;
	static u8 sbox(u8);
	static u8 inv_sbox(u8);
	static u8 xtime(u8 x) { return static_cast<u8>((x << 1) ^ ((x >> 7) * 0x1B)); }
	static u8 mul(u8 a, u8 b);
	void encrypt_block(const u8 in[16], u8 out[16]) const;
	void decrypt_block(const u8 in[16], u8 out[16]) const;
public:
	void set_key(const u8 *key, int bits);                 // 128 or 256
	void cbc_encrypt(u8 *iv, const u8 *in, u8 *out, u32 len);
	void cbc_decrypt(u8 *iv, const u8 *in, u8 *out, u32 len);
	void ctr_crypt(u8 *counter, const u8 *in, u8 *out, u32 len);   // same for encrypt and decrypt
};

/* Rijndael S-box, built once from the affine transform so no 256-byte literal sits in the source. */
inline u8 Aes::mul(u8 a, u8 b)
{
	u8 r = 0;
	for (int i = 0; i < 8; i++) { if (b & 1) r ^= a; const u8 hi = a & 0x80; a <<= 1; if (hi) a ^= 0x1B; b >>= 1; }
	return r;
}
inline u8 Aes::sbox(u8 x)
{
	static u8 box[256]; static bool made = false;
	if (!made) {
		u8 p = 1, q = 1;
		do {                                              // p *3, q /3 walk the field, the standard S-box generator
			p = static_cast<u8>(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0));
			q ^= q << 1; q ^= q << 2; q ^= q << 4; if (q & 0x80) q ^= 0x09;
			const u8 s = static_cast<u8>(q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^ (q << 4 | q >> 4) ^ 0x63);
			box[p] = s;
		} while (p != 1);
		box[0] = 0x63; made = true;
	}
	return box[x];
}
inline u8 Aes::inv_sbox(u8 x)
{
	static u8 inv[256]; static bool made = false;
	if (!made) { for (int i = 0; i < 256; i++) inv[sbox(static_cast<u8>(i))] = static_cast<u8>(i); made = true; }
	return inv[x];
}
inline void Aes::set_key(const u8 *key, int bits)
{
	const int nk = bits / 32; rounds = nk + 6;
	std::memcpy(rk, key, nk * 4);
	static const u8 rcon[] = { 0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1B,0x36,0x6C,0xD8,0xAB,0x4D };
	const int total = 4 * (rounds + 1);
	for (int i = nk; i < total; i++) {
		u8 t[4]; std::memcpy(t, rk + 4 * (i - 1), 4);
		if (i % nk == 0) {
			const u8 tmp = t[0]; t[0] = sbox(t[1]); t[1] = sbox(t[2]); t[2] = sbox(t[3]); t[3] = sbox(tmp);
			t[0] ^= rcon[i / nk - 1];
		} else if (nk > 6 && i % nk == 4) {
			for (int j = 0; j < 4; j++) t[j] = sbox(t[j]);
		}
		for (int j = 0; j < 4; j++) rk[4 * i + j] = rk[4 * (i - nk) + j] ^ t[j];
	}
}
inline void Aes::encrypt_block(const u8 in[16], u8 out[16]) const
{
	u8 s[16]; std::memcpy(s, in, 16);
	for (int i = 0; i < 16; i++) s[i] ^= rk[i];
	for (int r = 1; r <= rounds; r++) {
		u8 a[16];
		for (int i = 0; i < 16; i++) a[i] = sbox(s[i]);
		u8 b[16];                                         // shift rows
		static const int sh[16] = { 0,5,10,15,4,9,14,3,8,13,2,7,12,1,6,11 };
		for (int i = 0; i < 16; i++) b[i] = a[sh[i]];
		if (r < rounds) for (int c = 0; c < 4; c++) {     // mix columns
			u8 *col = b + 4 * c; const u8 c0 = col[0], c1 = col[1], c2 = col[2], c3 = col[3];
			col[0] = mul(c0, 2) ^ mul(c1, 3) ^ c2 ^ c3;
			col[1] = c0 ^ mul(c1, 2) ^ mul(c2, 3) ^ c3;
			col[2] = c0 ^ c1 ^ mul(c2, 2) ^ mul(c3, 3);
			col[3] = mul(c0, 3) ^ c1 ^ c2 ^ mul(c3, 2);
		}
		for (int i = 0; i < 16; i++) s[i] = b[i] ^ rk[16 * r + i];
	}
	std::memcpy(out, s, 16);
}
inline void Aes::decrypt_block(const u8 in[16], u8 out[16]) const
{
	u8 s[16]; std::memcpy(s, in, 16);
	for (int i = 0; i < 16; i++) s[i] ^= rk[16 * rounds + i];
	for (int r = rounds - 1; r >= 0; r--) {
		u8 b[16];                                         // inverse shift rows
		static const int ish[16] = { 0,13,10,7,4,1,14,11,8,5,2,15,12,9,6,3 };
		for (int i = 0; i < 16; i++) b[i] = inv_sbox(s[ish[i]]);
		for (int i = 0; i < 16; i++) b[i] ^= rk[16 * r + i];
		if (r > 0) for (int c = 0; c < 4; c++) {
			u8 *col = b + 4 * c; const u8 c0 = col[0], c1 = col[1], c2 = col[2], c3 = col[3];
			col[0] = mul(c0, 14) ^ mul(c1, 11) ^ mul(c2, 13) ^ mul(c3, 9);
			col[1] = mul(c0, 9) ^ mul(c1, 14) ^ mul(c2, 11) ^ mul(c3, 13);
			col[2] = mul(c0, 13) ^ mul(c1, 9) ^ mul(c2, 14) ^ mul(c3, 11);
			col[3] = mul(c0, 11) ^ mul(c1, 13) ^ mul(c2, 9) ^ mul(c3, 14);
		}
		std::memcpy(s, b, 16);
	}
	std::memcpy(out, s, 16);
}
inline void Aes::cbc_encrypt(u8 *iv, const u8 *in, u8 *out, u32 len)
{
	for (u32 o = 0; o < len; o += 16) {
		u8 blk[16]; for (int i = 0; i < 16; i++) blk[i] = in[o + i] ^ iv[i];
		encrypt_block(blk, out + o); std::memcpy(iv, out + o, 16);
	}
}
inline void Aes::cbc_decrypt(u8 *iv, const u8 *in, u8 *out, u32 len)
{
	for (u32 o = 0; o < len; o += 16) {
		u8 next[16]; std::memcpy(next, in + o, 16);
		u8 dec[16]; decrypt_block(in + o, dec);
		for (int i = 0; i < 16; i++) out[o + i] = dec[i] ^ iv[i];
		std::memcpy(iv, next, 16);
	}
}
inline void Aes::ctr_crypt(u8 *counter, const u8 *in, u8 *out, u32 len)
{
	for (u32 o = 0; o < len; o += 16) {
		u8 ks[16]; encrypt_block(counter, ks);
		const u32 n = len - o < 16 ? len - o : 16;
		for (u32 i = 0; i < n; i++) out[o + i] = in[o + i] ^ ks[i];
		for (int i = 15; i >= 0; i--) if (++counter[i]) break;      // big-endian increment
	}
}
}
