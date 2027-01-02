// Read and write a PS3 SELF the way scetool does, for the one case we need: the PS2 emulator, a 64-bit lv2 SELF, key
// revision 0, no NPDRM. Our own code (the repo is MIT); only the format and the choice of keys/modes come from scetool.
//
// The launcher uses this to patch the emulator on the console without shipping anything of Sony's: it decrypts the
// player's own SELF to an ELF (to_elf), our patch edits the ELF, and we write it back (from_elf) with fresh random
// metadata keys and a zero signature, which CFW accepts because it checks the format, not the signature. The keys come
// from webMAN at runtime; none are built in here.
#pragma once
#include <cstdint>
#include <cstring>
#include <array>
#include <string>
#include <vector>
#include <zlib.h>
#include "aes.hpp"
#include "sha1.hpp"

namespace selfcrypt {
using u8 = std::uint8_t; using u16 = std::uint16_t; using u32 = std::uint32_t; using u64 = std::uint64_t;
using bytes = std::vector<u8>;

/* ---- big-endian access (the format is big-endian; this is portable to the PC tests and the PPU) ---- */
inline u16 g16(const u8 *p) { return u16(p[0]) << 8 | p[1]; }
inline u32 g32(const u8 *p) { return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3]; }
inline u64 g64(const u8 *p) { u64 v = 0; for (int i = 0; i < 8; i++) v = v << 8 | p[i]; return v; }
inline void p16(u8 *p, u16 v) { p[0] = u8(v >> 8); p[1] = u8(v); }
inline void p32(u8 *p, u32 v) { for (int i = 0; i < 4; i++) p[i] = u8(v >> (24 - 8 * i)); }
inline void p64(u8 *p, u64 v) { for (int i = 0; i < 8; i++) p[i] = u8(v >> (56 - 8 * i)); }

inline u64 align(u64 x, u64 a) { return (x + a - 1) & ~(a - 1); }

/* ---- zlib, whole buffer at a time ---- */
inline bool inflate_to(const u8 *in, u32 in_len, u8 *out, u32 out_len)
{
	uLongf n = out_len;
	return uncompress(out, &n, in, in_len) == Z_OK && n == out_len;
}
inline bytes deflate_buf(const u8 *in, u32 in_len)
{
	uLongf bound = compressBound(in_len);
	bytes out(bound);
	if (compress2(out.data(), &bound, in, in_len, Z_BEST_COMPRESSION) != Z_OK) return {};
	out.resize(bound);
	return out;
}

/* Header field sizes, as the format fixes them. */
enum : u32 {
	SCEH = 0x20, SELFH = 0x50, APPINFO = 0x20, SECINFO = 0x20, SCEVER = 0x10, METAINFO = 0x40,
	METAH = 0x20, METASH = 0x30, SIG = 0x30, EHDR64 = 0x40, PHDR64 = 0x38, SHDR64 = 0x40,
	SCE_ALIGN = 0x10, HDR_ALIGN = 0x80,
	SEC_PHDR = 2, SEC_SHDR = 1,                           // metadata section types
};

/* What a rebuild keeps from the player's own SELF. All of it is read from the original: nothing is hardcoded. */
struct Template {
	u16 key_revision = 0;
	u64 auth_id = 0; u32 vendor_id = 0; u32 self_type = 3; u64 version = 0;
	u8 control_flags[0x20]{};                             // cleartext control info in the original
	u8 digest1[0x14]{};                                  // the fixed half of the digest; digest2 we recompute
	u8 cap_flags[0x20]{};                                // encrypted optional header in the original
	u8 sce_version[0x10]{};
	bool has_shdrs = true;
};

/* ---- decrypt a SELF to its ELF ---------------------------------------------------------------------- */
/* Fills elf_out, and if tpl is given, the pieces a rebuild needs. erk is 32 bytes, riv 16. Returns nullptr, or why not. */
inline const char *to_elf(const bytes &self, const u8 *erk, const u8 *riv, bytes &elf_out, Template *tpl = nullptr)
{
	if (self.size() < 0x600 || g32(&self[0]) != 0x53434500) return "Not a SCE file";       // 'SCE\0'
	if (g16(&self[0x08]) != 0 || g16(&self[0x0A]) != 1) return "Not a key-revision-0 SELF";
	const u32 meta_off = g32(&self[0x0C]);
	const u64 header_len = g64(&self[0x10]);
	const u64 elf_off = g64(&self[0x30]), phdr_off = g64(&self[0x38]), shdr_off = g64(&self[0x40]);
	const u64 ci_off = g64(&self[0x58]), ci_size = g64(&self[0x60]);
	if (self[elf_off + 4] != 2) return "Not a 64-bit ELF SELF";
	const u16 phnum = g16(&self[elf_off + 0x38]);
	const u16 shnum = g16(&self[elf_off + 0x3C]);
	const u64 e_shoff = g64(&self[elf_off + 0x28]);

	// metadata_info at 0x20 + meta_off, AES-256-CBC with erk/riv.
	const u64 mi_off = SCEH + meta_off;
	u8 mi[METAINFO]; std::memcpy(mi, &self[mi_off], METAINFO);
	{ Aes a; a.set_key(erk, 256); u8 iv[16]; std::memcpy(iv, riv, 16); a.cbc_decrypt(iv, mi, mi, METAINFO); }
	if (mi[0x10] != 0 || mi[0x30] != 0) return "Wrong keys: metadata did not decrypt";

	// The block from metadata_header to end of header is AES-128-CTR with mi key/iv.
	bytes hdr(self.begin(), self.begin() + header_len);
	const u64 mh_off = mi_off + METAINFO;
	{ Aes a; a.set_key(mi, 128); u8 ctr[16]; std::memcpy(ctr, mi + 0x20, 16); a.ctr_crypt(ctr, &hdr[mh_off], &hdr[mh_off], u32(header_len - mh_off)); }
	const u32 section_count = g32(&hdr[mh_off + 0x0C]);
	const u32 key_count = g32(&hdr[mh_off + 0x10]);
	const u64 msh_off = mh_off + METAH;
	const u64 keys_off = msh_off + u64(section_count) * METASH;

	// Rebuild the ELF: ehdr + phdrs from the cleartext header, then each PHDR section's data at its p_offset.
	bytes elf;
	auto need = [&](u64 n) { if (elf.size() < n) elf.resize(n, 0); };
	// ELF header + program headers.
	elf.assign(&self[elf_off], &self[elf_off] + EHDR64);
	need(g64(&self[elf_off + 0x20]) + u64(phnum) * PHDR64);                    // up to e_phoff + phdrs
	std::memcpy(&elf[g64(&self[elf_off + 0x20])], &self[phdr_off], u64(phnum) * PHDR64);

	for (u32 i = 0; i < section_count; i++) {
		const u8 *sh = &hdr[msh_off + u64(i) * METASH];
		const u64 data_off = g64(sh), data_size = g64(sh + 0x08);
		const u32 type = g32(sh + 0x10), index = g32(sh + 0x14);
		const u32 encrypted = g32(sh + 0x20), key_index = g32(sh + 0x24), iv_index = g32(sh + 0x28), compressed = g32(sh + 0x2C);
		if (type != SEC_PHDR) continue;                                       // shdrs handled below
		const u8 *ph = &self[phdr_off + u64(index) * PHDR64];
		const u64 p_off = g64(ph + 0x08), p_filesz = g64(ph + 0x20);
		bytes seg(&self[data_off], &self[data_off] + data_size);
		if (encrypted == 3) { Aes a; a.set_key(&hdr[keys_off + u64(key_index) * 0x10], 128); u8 iv[16]; std::memcpy(iv, &hdr[keys_off + u64(iv_index) * 0x10], 16); a.ctr_crypt(iv, seg.data(), seg.data(), u32(seg.size())); }
		need(p_off + p_filesz);
		if (compressed == 2) { if (!inflate_to(seg.data(), u32(seg.size()), &elf[p_off], u32(p_filesz))) return "A segment did not decompress"; }
		else std::memcpy(&elf[p_off], seg.data(), p_filesz);
	}
	// Section headers, from the last data section, at e_shoff.
	if (shdr_off) { need(e_shoff + u64(shnum) * SHDR64); std::memcpy(&elf[e_shoff], &self[shdr_off], u64(shnum) * SHDR64); }

	if (tpl) {
		tpl->key_revision = 0;
		tpl->auth_id = g64(&self[0x70]); tpl->vendor_id = g32(&self[0x78]); tpl->self_type = g32(&self[0x7C]); tpl->version = g64(&self[0x80]);
		std::memcpy(tpl->sce_version, &self[g64(&self[0x50])], 0x10);
		// Control infos (cleartext): walk for flags (type 1) and digest (type 2).
		for (u64 o = ci_off, end = ci_off + ci_size; o < end;) {
			const u32 t = g32(&self[o]), sz = g32(&self[o + 4]);
			if (t == 1) std::memcpy(tpl->control_flags, &self[o + 0x10], 0x20);
			else if (t == 2) std::memcpy(tpl->digest1, &self[o + 0x10], 0x14);
			if (!sz) break;
			o += sz;
		}
		// Cap flags: first optional header, in the decrypted block after the keys.
		const u64 oh_off = keys_off + u64(key_count) * 0x10;
		if (g32(&hdr[oh_off]) == 1) std::memcpy(tpl->cap_flags, &hdr[oh_off + 0x10], 0x20);
		tpl->has_shdrs = shdr_off != 0;
	}
	elf_out = std::move(elf);
	return nullptr;
}

/* ---- build a SELF from an ELF ----------------------------------------------------------------------- */
/* Writes self_out. rnd(p,n) supplies random bytes (the metadata keys). erk 32 bytes, riv 16. Returns nullptr or why not. */
template <class Rand>
inline const char *from_elf(const bytes &elf, const Template &t, const u8 *erk, const u8 *riv, Rand rnd, bytes &self_out)
{
	if (elf.size() < EHDR64 || elf[4] != 2) return "Not a 64-bit ELF";
	const u64 e_phoff = g64(&elf[0x20]), e_shoff = g64(&elf[0x28]);
	const u16 phnum = g16(&elf[0x38]), shnum = g16(&elf[0x3C]);
	const bool shdrs = t.has_shdrs && shnum != 0;

	struct Sec { bytes data; u32 type, index; bool enc, comp; };
	std::vector<Sec> secs;
	std::vector<std::array<u32, 3>> si;                  // per phdr: size, compressed(1/2), encrypted(0/1)
	for (u16 i = 0; i < phnum; i++) {
		const u8 *ph = &elf[e_phoff + u64(i) * PHDR64];
		const u32 p_type = g32(ph), p_off = u32(g64(ph + 0x08)), p_filesz = u32(g64(ph + 0x20));
		const bool load = p_type == 1 || p_type == 0x700000A4 || p_type == 0x700000A8;
		bytes raw(&elf[p_off], &elf[p_off] + p_filesz);
		bytes comp = p_filesz ? deflate_buf(raw.data(), p_filesz) : bytes{};
		const bool use_comp = !comp.empty() && comp.size() < raw.size();
		secs.push_back({ use_comp ? comp : raw, SEC_PHDR, i, load, use_comp });
		si.push_back({ p_filesz, use_comp ? 2u : 1u, load ? 1u : 0u });
	}
	if (shdrs) secs.push_back({ bytes(&elf[e_shoff], &elf[e_shoff] + u64(shnum) * SHDR64), SEC_SHDR, phnum, false, false });
	const u32 section_count = u32(secs.size());

	// Key array and per-section indices (mirrors scetool: 0x60 HMAC region, then key+iv when encrypted).
	u32 key_count = 0, keys_len = 0;
	std::vector<u32> sha1_i(section_count), key_i(section_count), iv_i(section_count);
	for (u32 i = 0; i < section_count; i++) {
		if (secs[i].enc) { sha1_i[i] = key_count; key_i[i] = key_count + 6; iv_i[i] = key_count + 7; key_count += 8; keys_len += 0x80; }
		else { sha1_i[i] = key_count; key_i[i] = 0xFFFFFFFF; iv_i[i] = 0xFFFFFFFF; key_count += 6; keys_len += 0x60; }
	}
	bytes keys(keys_len); rnd(keys.data(), keys_len);

	// Layout of the header.
	u32 ci_len = 0x30 + 0x40;                            // flags control info + digest control info
	u32 oh_len = 0x30;                                   // one cap-flags optional header
	u64 off = 0;
	auto place = [&](u64 sz) { u64 o = off; off = align(off + sz, SCE_ALIGN); return o; };
	place(SCEH);
	const u64 off_selfh = place(SELFH), off_ai = place(APPINFO);
	const u64 off_ehdr = place(EHDR64), off_phdr = place(u64(phnum) * PHDR64);
	const u64 off_si = place(u64(phnum) * SECINFO), off_sv = place(SCEVER), off_cis = place(ci_len);
	const u64 off_metai = place(METAINFO), off_metah = place(METAH);
	const u64 off_metash = place(u64(section_count) * METASH), off_keys = place(keys_len);
	const u64 off_ohs = place(oh_len), off_sig = place(SIG);
	const u64 header_len = align(off, HDR_ALIGN);

	// Section data offsets (after the header, each aligned).
	std::vector<u64> data_off(section_count);
	u64 coff = header_len, data_len = 0;
	for (u32 i = 0; i < section_count; i++) { data_off[i] = coff; data_len = coff + secs[i].data.size() - header_len; coff = align(coff + secs[i].data.size(), SCE_ALIGN); }

	bytes buf(header_len, 0);
	// SCE header.
	p32(&buf[0], 0x53434500); p32(&buf[4], 2); p16(&buf[8], 0); p16(&buf[0x0A], 1);
	p32(&buf[0x0C], u32(off_metai - SCEH)); p64(&buf[0x10], header_len); p64(&buf[0x18], data_len);
	// SELF header.
	p64(&buf[off_selfh + 0x00], 3); p64(&buf[off_selfh + 0x08], off_ai); p64(&buf[off_selfh + 0x10], off_ehdr);
	p64(&buf[off_selfh + 0x18], off_phdr); p64(&buf[off_selfh + 0x20], shdrs ? data_off[section_count - 1] : 0);
	p64(&buf[off_selfh + 0x28], off_si); p64(&buf[off_selfh + 0x30], off_sv); p64(&buf[off_selfh + 0x38], off_cis);
	p64(&buf[off_selfh + 0x40], ci_len);
	// App info.
	p64(&buf[off_ai + 0x00], t.auth_id); p32(&buf[off_ai + 0x08], t.vendor_id); p32(&buf[off_ai + 0x0C], t.self_type); p64(&buf[off_ai + 0x10], t.version);
	// ELF header + program headers (copied from the ELF).
	std::memcpy(&buf[off_ehdr], &elf[0], EHDR64);
	std::memcpy(&buf[off_phdr], &elf[e_phoff], u64(phnum) * PHDR64);
	// Section info.
	for (u16 i = 0; i < phnum; i++) { u8 *s = &buf[off_si + u64(i) * SECINFO]; p64(s, data_off[i]); p64(s + 8, secs[i].data.size()); p32(s + 0x10, si[i][1]); p32(s + 0x1C, si[i][2]); }
	// SCE version (copied).
	std::memcpy(&buf[off_sv], t.sce_version, 0x10);
	// Control infos: flags then digest (digest2 = SHA1 of the whole ELF).
	p32(&buf[off_cis], 1); p32(&buf[off_cis + 4], 0x30); p64(&buf[off_cis + 8], 1); std::memcpy(&buf[off_cis + 0x10], t.control_flags, 0x20);
	{ u8 *d = &buf[off_cis + 0x30]; p32(d, 2); p32(d + 4, 0x40); p64(d + 8, 0); std::memcpy(d + 0x10, t.digest1, 0x14);
	  Sha1 s; s.add(elf.data(), u32(elf.size())); s.done(d + 0x24); p64(d + 0x38, 0); }
	// Metadata info: random key/iv, zero pads.
	rnd(&buf[off_metai], 0x10); std::memset(&buf[off_metai + 0x10], 0, 0x10); rnd(&buf[off_metai + 0x20], 0x10); std::memset(&buf[off_metai + 0x30], 0, 0x10);
	// Metadata header.
	p64(&buf[off_metah + 0x00], off_sig); p32(&buf[off_metah + 0x08], 1); p32(&buf[off_metah + 0x0C], section_count);
	p32(&buf[off_metah + 0x10], key_count); p32(&buf[off_metah + 0x14], oh_len);
	// Metadata section headers.
	for (u32 i = 0; i < section_count; i++) {
		u8 *s = &buf[off_metash + u64(i) * METASH];
		p64(s, data_off[i]); p64(s + 8, secs[i].data.size());
		p32(s + 0x10, secs[i].type); p32(s + 0x14, secs[i].index); p32(s + 0x18, 2 /*hashed*/); p32(s + 0x1C, sha1_i[i]);
		p32(s + 0x20, secs[i].enc ? 3 : 1); p32(s + 0x24, key_i[i]); p32(s + 0x28, iv_i[i]); p32(s + 0x2C, secs[i].comp ? 2 : 1);
	}
	// Per-section HMAC-SHA1 over the final (compressed) section data, into the key array.
	for (u32 i = 0; i < section_count; i++) { std::memset(&keys[sha1_i[i] * 0x10], 0, 0x20); hmac_sha1(&keys[(sha1_i[i] + 2) * 0x10], 0x40, secs[i].data.data(), u32(secs[i].data.size()), &keys[sha1_i[i] * 0x10]); }
	std::memcpy(&buf[off_keys], keys.data(), keys_len);
	// Optional header: cap flags (copied). Signature left zero.
	p32(&buf[off_ohs], 1); p32(&buf[off_ohs + 4], 0x30); p64(&buf[off_ohs + 8], 0); std::memcpy(&buf[off_ohs + 0x10], t.cap_flags, 0x20);

	// Encrypt: header block (CTR), then metadata info (CBC).
	{ Aes a; a.set_key(&buf[off_metai], 128); u8 ctr[16]; std::memcpy(ctr, &buf[off_metai + 0x20], 16); a.ctr_crypt(ctr, &buf[off_metah], &buf[off_metah], u32(header_len - off_metah)); }
	{ Aes a; a.set_key(erk, 256); u8 iv[16]; std::memcpy(iv, riv, 16); a.cbc_encrypt(iv, &buf[off_metai], &buf[off_metai], METAINFO); }

	// Assemble: header, then each (encrypted) section at its offset.
	self_out.assign(buf.begin(), buf.end());
	self_out.resize(coff, 0);
	for (u32 i = 0; i < section_count; i++) {
		bytes d = secs[i].data;
		if (secs[i].enc) { Aes a; a.set_key(&keys[key_i[i] * 0x10], 128); u8 iv[16]; std::memcpy(iv, &keys[iv_i[i] * 0x10], 16); a.ctr_crypt(iv, d.data(), d.data(), u32(d.size())); }
		std::memcpy(&self_out[data_off[i]], d.data(), d.size());
	}
	return nullptr;
}
}
