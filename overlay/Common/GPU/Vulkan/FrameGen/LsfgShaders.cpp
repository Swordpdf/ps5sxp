// PS5SXP: the frame generation shaders of the player's own Lossless.dll, as GLSL (LsfgShaders.h).
// Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later
//
// Reads the D3D bytecode (DXBC: its RDEF and SHEX chunks). Only what these shaders use is known. Anything else fails.

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>
#include <vector>

#include "Common/Crypto/sha256.h"
#include "Common/GPU/Vulkan/FrameGen/LsfgShaders.h"

namespace {

typedef std::vector<int> Comps;
typedef std::string Str;

Str F(const char *format, ...) {
	char text[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	return text;
}

struct Reader {
	const uint8_t *data = nullptr;
	size_t size = 0;
	bool bad = false;

	uint32_t U32(size_t at) {
		if (at > size || size - at < 4) {
			bad = true;
			return 0;
		}
		return data[at] | (data[at + 1] << 8) | (data[at + 2] << 16) | ((uint32_t)data[at + 3] << 24);
	}
	uint32_t U16(size_t at) {
		if (at > size || size - at < 2) {
			bad = true;
			return 0;
		}
		return data[at] | (data[at + 1] << 8);
	}
};

enum Kind { NONE, REG, IMM, CB, ICB, INPUT, TEX, SAMP, UAV, TGSM, NUL };

struct Operand {
	Kind kind = NONE;
	int num = 0;      // for INPUT the operand's type
	Comps sel;
	bool neg = false, abs = false;
	std::vector<uint32_t> imm;
	int cbReg = 0;
	int indexReg = -1, indexComp = 0;  // icb[r + num]
};

struct Instr {
	int op = 0;
	bool sat = false, nonZero = false, haveOffset = false, sync = false;
	int offset[2]{};
	int variant = 0;  // resinfo: 0 float, 1 1/float, 2 uint
	int dim = 0;
	std::vector<Operand> ops;
};

enum Op {
	ADD = 0, AND = 1, DIV = 14, DP2 = 15, DP3 = 16, DP4 = 17, ELSE = 18, ENDIF = 21, EQ = 24, EXP = 25, FRC = 26, FTOI = 27, FTOU = 28,
	GE = 29, IADD = 30, IF = 31, IEQ = 32, IGE = 33, ILT = 34, IMAD = 35, IMUL = 38, INE = 39, INEG = 40, ISHL = 41, ISHR = 42,
	ITOF = 43, LD = 45, LOG = 47, LT = 49, MAD = 50, MIN = 51, MAX = 52, CUSTOMDATA = 53, MOV = 54, MOVC = 55, MUL = 56, NE = 57,
	NOT = 59, OR = 60, RESINFO = 61, RET = 62, ROUND_NE = 64, ROUND_NI = 65, ROUND_PI = 66, ROUND_Z = 67, RSQ = 68, SAMPLE_L = 72,
	SQRT = 75, ULT = 79, UGE = 80, UMAX = 83, UMIN = 84, USHR = 85, UTOF = 86, XOR = 87, DCL_RESOURCE = 88, DCL_CB = 89, DCL_SAMPLER = 90,
	DCL_INPUT = 95, DCL_TEMPS = 104, DCL_FLAGS = 106, UBFE = 138, BFI = 140, DCL_GROUP = 155, DCL_UAV = 156, DCL_TGSM = 160,
	STORE_UAV = 164, LD_STRUCTURED = 167, STORE_STRUCTURED = 168, SYNC = 190,
};

struct Member { char base; int comps; int offset; };

const char XYZW[] = "xyzw";

Str Swz(const Comps &c) {
	if (c == Comps{ 0, 1, 2, 3 })
		return "";
	Str s = ".";
	for (int k : c)
		s += XYZW[k];
	return s;
}

Str Type(char ctx, int n) {
	const char *one = ctx == 'F' ? "float" : ctx == 'I' ? "int" : ctx == 'U' ? "uint" : "bool";
	const char *many = ctx == 'F' ? "vec" : ctx == 'I' ? "ivec" : ctx == 'U' ? "uvec" : "bvec";
	return n == 1 ? one : F("%s%d", many, n);
}

uint32_t BitsOf(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }

// The shortest decimal that is the same float. Empty for what has none (denormals, infinities, NaN).
Str FloatText(uint32_t bits) {
	if (bits == 0)
		return "0.0";
	const uint32_t e = (bits >> 23) & 0xff;
	if (e == 0 || e == 0xff)
		return "";
	float f;
	memcpy(&f, &bits, 4);
	for (int digits = 1; digits < 18; digits++) {
		Str s = F("%.*g", digits, (double)f);
		if (BitsOf((float)strtod(s.c_str(), nullptr)) == bits) {
			if (s.find_first_of(".eE") == Str::npos)
				s += ".0";
			return s;
		}
	}
	return "";
}
Str IntText(uint32_t bits) { return bits == 0x80000000u ? Str("int(0x80000000u)") : F("%d", (int)bits); }
Str UintText(uint32_t bits) { return bits < 0x10000 ? F("%uu", bits) : F("0x%08xu", bits); }

Str Join(char ctx, const std::vector<Str> &parts) {
	if (parts.size() == 1)
		return parts[0];
	Str s = Type(ctx, (int)parts.size()) + "(" + parts[0];
	if (!std::all_of(parts.begin(), parts.end(), [&](const Str &p) { return p == parts[0]; })) {
		for (size_t i = 1; i < parts.size(); i++)
			s += ", " + parts[i];
	}
	return s + ")";
}

Str Convert(const Str &e, char have, char want, int n) {
	if (have == want)
		return e;
	if (have == 'F')
		return (want == 'I' ? "floatBitsToInt(" : "floatBitsToUint(") + e + ")";
	if (want == 'F')
		return (have == 'I' ? "intBitsToFloat(" : "uintBitsToFloat(") + e + ")";
	return Type(want, n) + "(" + e + ")";
}

class Translator {
public:
	Translator(const uint8_t *data, size_t size, const char *formats) : formats_(formats) {
		file_.data = data;
		file_.size = size;
	}

	bool Run(Str *glsl, Str *error) {
		Parse();
		if (error_.empty() && !group_[0])
			Fail("no thread group");
		if (error_.empty())
			Scan();
		for (const Instr &i : instrs_) {
			if (!error_.empty())
				break;
			Emit(i);
		}
		if (error_.empty() && depth_ != 1)
			Fail("if without endif");
		if (error_.empty())
			*glsl = Finish();
		*error = error_;
		return error_.empty();
	}

private:
	void Fail(const Str &what) {
		if (error_.empty())
			error_ = what;
	}

	// ---- Reading.

	uint32_t Tok(size_t i) {
		const uint32_t v = code_.U32(i * 4);
		if (code_.bad)
			Fail("the code ends too early");
		return v;
	}

	void Parse() {
		if (file_.size < 32 || memcmp(file_.data, "DXBC", 4) != 0 || file_.U32(24) != file_.size)
			return Fail("not D3D bytecode");
		const uint32_t count = file_.U32(28);
		Reader rdef;
		for (uint32_t i = 0; i < count && !file_.bad; i++) {
			const uint32_t at = file_.U32(32 + i * 4), size = file_.U32((size_t)at + 4);
			if (file_.bad || (size_t)at + 8 + size > file_.size)
				return Fail("a chunk runs past the end");
			Reader chunk;
			chunk.data = file_.data + at + 8;
			chunk.size = size;
			if (!memcmp(file_.data + at, "RDEF", 4))
				rdef = chunk;
			else if (!memcmp(file_.data + at, "SHEX", 4) || !memcmp(file_.data + at, "SHDR", 4))
				code_ = chunk;
		}
		if (!rdef.data || !code_.data)
			return Fail("no RDEF or no SHEX chunk");
		ParseReflection(rdef);
		if (error_.empty())
			ParseCode();
	}

	void ParseReflection(Reader &r) {
		const uint32_t cbs = r.U32(0), cbAt = r.U32(4), binds = r.U32(8), bindAt = r.U32(12);
		std::vector<std::vector<Member>> buffers;
		for (uint32_t i = 0; i < cbs && !r.bad; i++) {
			const size_t c = (size_t)cbAt + i * 24;
			const uint32_t vars = r.U32(c + 4), varAt = r.U32(c + 8);
			std::vector<Member> members;
			for (uint32_t k = 0; k < vars && !r.bad; k++) {
				const size_t v = (size_t)varAt + k * 40, type = r.U32(v + 16);
				const uint32_t cls = r.U16(type), base = r.U16(type + 2), cols = r.U16(type + 6);
				Member m;
				m.base = base == 3 ? 'F' : base == 2 ? 'I' : 'U';
				m.comps = cls == 1 && cols > 1 ? cols : 1;
				m.offset = r.U32(v + 4);
				if (r.U16(type + 8) || cls > 1 || (base != 1 && base != 2 && base != 3 && base != 19) || r.U32(v + 8) != 4u * m.comps || m.offset % 4)
					return Fail("a constant buffer's member");
				members.push_back(m);
			}
			buffers.push_back(members);
		}
		size_t next = 0;
		for (uint32_t i = 0; i < binds && !r.bad; i++) {
			const size_t b = (size_t)bindAt + i * 32;
			if (r.U32(b + 4) == 0) {
				if (next >= buffers.size())
					return Fail("constant buffers without reflection data");
				cbMembers_[r.U32(b + 20)] = buffers[next++];
			}
		}
		if (r.bad)
			Fail("the reflection data ends too early");
	}

	Operand ReadOperand(size_t &i) {
		Operand o;
		const uint32_t t = Tok(i++);
		const int comps = t & 3, type = (t >> 12) & 0xff, dims = (t >> 20) & 3;
		if (t >> 31) {
			const uint32_t e = Tok(i++);
			const int mod = (e >> 6) & 0xff;
			if ((e & 0x3f) != 1 || (e >> 31) || mod > 3)
				Fail("an extended operand");
			o.neg = mod == 1 || mod == 3;
			o.abs = mod == 2 || mod == 3;
		}
		if (comps == 2) {
			const int mode = (t >> 2) & 3;
			for (int c = 0; c < 4; c++) {
				if (mode == 0 && (t & (16u << c)))
					o.sel.push_back(c);
				else if (mode == 1)
					o.sel.push_back((t >> (4 + 2 * c)) & 3);
			}
			if (mode == 2)
				o.sel.push_back((t >> 4) & 3);
			else if (mode == 3)
				Fail("a component selection");
		}
		if (type == 4) {
			o.kind = IMM;
			for (int k = 0; k < (comps == 1 ? 1 : 4); k++)
				o.imm.push_back(Tok(i++));
			return o;
		}
		int index[3]{};
		for (int d = 0; d < dims && error_.empty(); d++) {
			const int rep = (t >> (22 + 3 * d)) & 7;
			if (rep == 0 || rep == 3)
				index[d] = Tok(i++);
			if (rep == 2 || rep == 3) {
				const Operand reg = ReadOperand(i);
				if (type != 9 || reg.kind != REG || reg.sel.size() != 1 || reg.neg || reg.abs)
					Fail("an index");
				else {
					o.indexReg = reg.num;
					o.indexComp = reg.sel[0];
				}
			} else if (rep != 0) {
				Fail("an index");
			}
		}
		o.num = index[0];
		switch (type) {
		case 0: o.kind = REG; break;
		case 6: o.kind = SAMP; break;
		case 7: o.kind = TEX; break;
		case 8: o.kind = CB; o.cbReg = index[1]; break;
		case 9: o.kind = ICB; break;
		case 13: o.kind = NUL; break;
		case 30: o.kind = UAV; break;
		case 31: o.kind = TGSM; break;
		case 32: case 33: case 34: case 36: o.kind = INPUT; o.num = type; break;
		default: Fail(F("operand type %d", type));
		}
		return o;
	}

	void ParseCode() {
		if (Tok(0) != 0x00050050)
			return Fail("not a cs_5_0 shader");
		const size_t length = Tok(1);
		size_t i = 2;
		while (i < length && error_.empty()) {
			const uint32_t t = Tok(i);
			const int op = t & 0x7ff;
			if (op == CUSTOMDATA) {
				const uint32_t n = Tok(i + 1);
				if ((t >> 11) != 3 || n < 2 || (n - 2) % 4)
					return Fail("custom data");
				for (size_t k = i + 2; k < i + n && error_.empty(); k++)
					icb_.push_back(Tok(k));
				i += n;
				continue;
			}
			const size_t end = i + ((t >> 24) & 0x7f);
			if (end == i)
				return Fail("an empty instruction");
			size_t j = i + 1;
			Instr ins;
			ins.op = op;
			for (uint32_t ext = t >> 31; ext && error_.empty();) {
				const uint32_t e = Tok(j++);
				if ((e & 0x3f) == 1) {
					ins.haveOffset = true;
					for (int k = 0; k < 2; k++) {
						const int v = (e >> (9 + 4 * k)) & 15;
						ins.offset[k] = v & 8 ? v - 16 : v;
					}
				} else if ((e & 0x3f) == 2) {
					ins.dim = (e >> 6) & 0x1f;
				} else if ((e & 0x3f) != 3) {
					Fail("an extended instruction");
				}
				ext = e >> 31;
			}
			switch (op) {
			case DCL_FLAGS:
			case DCL_INPUT:
				break;
			case DCL_CB: {
				const Operand o = ReadOperand(j);
				if ((t >> 11) & 1)
					Fail("a constant buffer with changing indices");
				cbs_[o.num] = o.cbReg;
				break;
			}
			case DCL_SAMPLER:
				samplers_.insert(ReadOperand(j).num);
				break;
			case DCL_RESOURCE:
			case DCL_UAV: {
				const Operand o = ReadOperand(j);
				if (((t >> 11) & 0x1f) != 3 || (Tok(j) & 15) != 5)
					Fail("a resource that is no 2D texture");
				(op == DCL_UAV ? uavs_ : textures_).push_back(o.num);
				break;
			}
			case DCL_TEMPS:
				temps_ = Tok(j);
				break;
			case DCL_TGSM: {
				const int n = ReadOperand(j).num;
				tgsm_[n] = { (int)Tok(j), (int)Tok(j + 1) };
				break;
			}
			case DCL_GROUP:
				for (int k = 0; k < 3; k++)
					group_[k] = Tok(j + k);
				break;
			default:
				ins.nonZero = (t >> 18) & 1;
				ins.variant = (t >> 11) & 3;
				ins.sat = op != IF && op != SYNC && ((t >> 13) & 1);
				ins.sync = op == SYNC && (t >> 11 & 15) == 3;
				while (j < end && error_.empty())
					ins.ops.push_back(ReadOperand(j));
				if (j != end)
					Fail("an instruction's operands run past it");
				instrs_.push_back(ins);
			}
			i = end;
		}
	}

	// ---- What's bound where.

	static Str PairName(int t, int s) { return s < 0 ? F("t%d", t) : F("t%d_s%d", t, s); }

	void Scan() {
		std::map<int, std::set<int>> used;
		for (const Instr &ins : instrs_) {
			if (ins.op == SYNC)
				synced_ = true;
			for (const Operand &o : ins.ops) {
				if (o.kind == TEX) {
					if (std::find(textures_.begin(), textures_.end(), o.num) == textures_.end())
						return Fail("a texture isn't declared");
					int s = -1;
					if (ins.op == SAMPLE_L) {
						if (ins.ops.size() != 5 || ins.ops[3].kind != SAMP || !samplers_.count(ins.ops[3].num))
							return Fail("a sampler isn't declared");
						s = ins.ops[3].num;
					}
					used[o.num].insert(s);
				} else if (o.kind == UAV) {
					if (std::find(uavs_.begin(), uavs_.end(), o.num) == uavs_.end())
						return Fail("an image isn't declared");
					usedUavs_.insert(o.num);
				}
			}
		}
		for (auto &[t, samplers] : used) {
			if (samplers.size() > 1)
				samplers.erase(-1);
			for (int s : samplers)
				pairs_.push_back({ t, s });
		}
		for (const auto &[index, regs] : cbs_) {
			if (!cbMembers_.count(index))
				return Fail("a constant buffer without reflection data");
		}
	}

	Str AnySamplerOf(int t) {
		for (const auto &p : pairs_) {
			if (p.first == t)
				return PairName(p.first, p.second);
		}
		Fail("a texture isn't bound");
		return "";
	}

	// ---- Values.

	Comps SelFor(const Operand &o, const Comps &idxs) {
		Comps out;
		for (int i : idxs) {
			if (o.kind == IMM)
				out.push_back(o.imm.size() == 4 ? i : 0);
			else if (o.sel.size() == 4)
				out.push_back(o.sel[i]);
			else if (o.sel.size() == 1)
				out.push_back(o.sel[0]);
			else {
				Fail("a source's components");
				out.push_back(0);
			}
		}
		return out;
	}

	Str Imm(const Operand &o, const Comps &comps, char ctx) {
		std::vector<Str> parts;
		bool plain = true, isInt = true;
		for (int c : comps) {
			const uint32_t v = o.imm[c];
			parts.push_back(ctx == 'F' ? FloatText(v) : ctx == 'I' ? IntText(v) : UintText(v));
			plain = plain && !parts.back().empty();
			isInt = isInt && (v < 0x00800000 || v >= 0xff800000);
		}
		if (plain)
			return Join(ctx, parts);
		for (size_t k = 0; k < comps.size(); k++)
			parts[k] = isInt ? IntText(o.imm[comps[k]]) : F("0x%08xu", o.imm[comps[k]]);
		return isInt ? "intBitsToFloat(" + Join('I', parts) + ")" : "uintBitsToFloat(" + Join('U', parts) + ")";
	}

	Str CbScalar(const Operand &o, int comp, char ctx) {
		const int at = o.cbReg * 16 + comp * 4;
		if (cbs_.count(o.num)) {
			for (const Member &m : cbMembers_[o.num]) {
				if (m.offset <= at && at < m.offset + 4 * m.comps) {
					Str e = F("cb%d.m%d", o.num, m.offset);
					if (m.comps > 1)
						e += Str(".") + XYZW[(at - m.offset) / 4];
					return Convert(e, m.base, ctx, 1);
				}
			}
		}
		Fail("a constant that's in no member of its buffer");
		return "";
	}

	Str Src(const Operand &o, const Comps &idxs, char ctx) {
		const Comps comps = SelFor(o, idxs);
		const int n = (int)comps.size();
		std::vector<Str> parts;
		Str e;
		switch (o.kind) {
		case IMM:
			return Imm(o, comps, ctx);
		case REG:
			if (o.num >= temps_)
				Fail("a register isn't declared");
			e = Convert(F("r%d", o.num) + Swz(comps), 'F', ctx, n);
			break;
		case CB:
			for (int c : comps)
				parts.push_back(CbScalar(o, c, ctx));
			e = Join(ctx, parts);
			break;
		case ICB: {
			Str index = UintText(o.num);
			if (o.indexReg >= 0)
				index = F("floatBitsToUint(r%d.%c) + ", o.indexReg, XYZW[o.indexComp]) + index;
			for (int c : comps)
				parts.push_back(Convert("dx_icb(" + index + ")." + XYZW[c], 'U', ctx, 1));
			e = Join(ctx, parts);
			break;
		}
		case INPUT:
			if (o.num == 36)
				e = Convert(Join('U', std::vector<Str>(n, "gl_LocalInvocationIndex")), 'U', ctx, n);
			else
				e = Convert((o.num == 32 ? "gl_GlobalInvocationID" : o.num == 33 ? "gl_WorkGroupID" : "gl_LocalInvocationID") + Swz(comps), 'U', ctx, n);
			break;
		default:
			Fail("an operand that has no value");
		}
		if (o.abs) {
			if (ctx == 'U')
				Fail("|x| of an unsigned operand");
			e = "abs(" + e + ")";
		}
		return o.neg ? "-" + e : e;
	}

	Comps Mask(const Operand &o) {
		if (o.kind != REG || o.neg || o.abs || o.num >= temps_ || !std::is_sorted(o.sel.begin(), o.sel.end()))
			Fail("a destination");
		return o.sel.empty() ? Comps{ 0, 1, 2, 3 } : o.sel;
	}

	void Line(const Str &text) { body_ += Str(depth_ * 4, ' ') + text + "\n"; }
	void Assign(const Operand &dst, const Str &e, char have = 'F') {
		const Comps idxs = Mask(dst);
		Line(F("r%d", dst.num) + Swz(idxs) + " = " + Convert(e, have, 'F', (int)idxs.size()) + ";");
	}

	// ---- Instructions. In a pattern, $0 to $2 are the sources.

	void Plain(const Instr &ins, const char *pattern, char ctx, int sources) {
		if ((int)ins.ops.size() != 1 + sources)
			return Fail("an instruction's operands");
		const Comps idxs = Mask(ins.ops[0]);
		Str src[4], e;
		for (int k = 0; k < sources; k++)
			src[k] = Src(ins.ops[1 + k], idxs, ctx);
		for (const char *p = pattern; *p; p++) {
			if (*p == '$')
				e += src[*++p - '0'];
			else
				e += *p;
		}
		Assign(ins.ops[0], ins.sat ? "clamp(" + e + ", 0.0, 1.0)" : e, ctx);
	}

	void Compare(const Instr &ins, char ctx, const char *op, const char *fn) {
		if (ins.ops.size() != 3)
			return Fail("an instruction's operands");
		const Comps idxs = Mask(ins.ops[0]);
		const Str a = Src(ins.ops[1], idxs, ctx), b = Src(ins.ops[2], idxs, ctx);
		helpers_.insert(F("mask%d", (int)idxs.size()));
		Assign(ins.ops[0], idxs.size() == 1 ? "dx_mask(" + a + " " + op + " " + b + ")" : Str("dx_mask(") + fn + "(" + a + ", " + b + "))", 'U');
	}

	void Dot(const Instr &ins, int n) {
		if (ins.ops.size() != 3)
			return Fail("an instruction's operands");
		Comps r;
		for (int k = 0; k < n; k++)
			r.push_back(k);
		Str e = "dot(" + Src(ins.ops[1], r, 'F') + ", " + Src(ins.ops[2], r, 'F') + ")";
		if (ins.sat)
			e = "clamp(" + e + ", 0.0, 1.0)";
		const int out = (int)Mask(ins.ops[0]).size();
		Assign(ins.ops[0], out == 1 ? e : Type('F', out) + "(" + e + ")");
	}

	void Shift(const Instr &ins, char ctx, const char *op) {
		if (ins.ops.size() != 3)
			return Fail("an instruction's operands");
		const Comps idxs = Mask(ins.ops[0]);
		const Operand &by = ins.ops[2];
		Str b;
		if (by.kind == IMM) {
			std::vector<Str> parts;
			for (int c : SelFor(by, idxs))
				parts.push_back(F(ctx == 'U' ? "%uu" : "%u", by.imm[c] & 31));
			b = Join(ctx, parts);
		} else {
			b = "(" + Src(by, idxs, 'U') + " & 31u)";
			if (ctx == 'I')
				b = Type('I', (int)idxs.size()) + b;
		}
		Assign(ins.ops[0], Src(ins.ops[1], idxs, ctx) + " " + op + " " + b, ctx);
	}

	void Helper(const Instr &ins, const char *name, char from, char to, int sources) {
		if ((int)ins.ops.size() != 1 + sources)
			return Fail("an instruction's operands");
		const Comps idxs = Mask(ins.ops[0]);
		helpers_.insert(F("%s%d", name, (int)idxs.size()));
		Str e = Str("dx_") + name + "(";
		for (int k = 0; k < sources; k++)
			e += (k ? ", " : "") + Src(ins.ops[1 + k], idxs, from);
		Assign(ins.ops[0], e + ")", to);
	}

	void Texture(const Operand &dst, const Operand &tex, const Str &call) {
		const Comps idxs = Mask(dst);
		if (tex.sel.size() != 4)
			return Fail("a texture's components");
		Assign(dst, call + Swz(SelFor(tex, idxs)));
	}

	void ResInfo(const Instr &ins) {
		if (ins.ops.size() != 3 || ins.ops[2].sel.size() != 4)
			return Fail("resinfo");
		const Operand &mip = ins.ops[1], &res = ins.ops[2];
		const Comps comps = SelFor(res, Mask(ins.ops[0]));
		Str size, levels;
		if (res.kind == TEX) {
			size = "textureSize(" + AnySamplerOf(res.num) + ", " + Src(mip, { 0 }, 'I') + ")";
			levels = "textureQueryLevels(" + AnySamplerOf(res.num) + ")";
		} else if (res.kind == UAV && mip.kind == IMM && mip.imm[0] == 0) {
			size = F("imageSize(u%d)", res.num);
		} else {
			return Fail("resinfo");
		}
		const char ctx = ins.variant == 2 ? 'U' : 'F';
		const bool inverse = ins.variant == 1;
		if (std::all_of(comps.begin(), comps.end(), [](int c) { return c < 2; })) {
			const Str sz = comps == Comps{ 0, 1 } ? size : size + Swz(comps);
			Assign(ins.ops[0], (inverse ? "1.0 / " : "") + Type(ctx, (int)comps.size()) + "(" + sz + ")", ctx);
			return;
		}
		std::vector<Str> parts;
		for (int c : comps) {
			if (c < 2)
				parts.push_back((inverse ? "1.0 / " : "") + Type(ctx, 1) + "(" + size + "." + XYZW[c] + ")");
			else if (c == 2)
				parts.push_back(ctx == 'U' ? "0u" : "0.0");
			else if (levels.empty())
				return Fail("the levels of an image");
			else
				parts.push_back(Type(ctx, 1) + "(" + levels + ")");
		}
		Assign(ins.ops[0], Join(ctx, parts), ctx);
	}

	void Emit(const Instr &ins) {
		const std::vector<Operand> &o = ins.ops;
		const auto need = [&](size_t n) {
			if (o.size() != n)
				Fail("an instruction's operands");
			return o.size() == n;
		};
		switch (ins.op) {
		case MOV: return Plain(ins, "$0", 'F', 1);
		case ADD: return Plain(ins, "$0 + $1", 'F', 2);
		case MUL: return Plain(ins, "$0 * $1", 'F', 2);
		case DIV: return Plain(ins, "$0 / $1", 'F', 2);
		case MAD: return Plain(ins, "$0 * $1 + $2", 'F', 3);
		// GLSL gives its first argument when one is NaN, D3D the other one.
		case MIN: return Plain(ins, "min($1, $0)", 'F', 2);
		case MAX: return Plain(ins, "max($0, $1)", 'F', 2);
		case EXP: return Plain(ins, "exp2($0)", 'F', 1);
		case LOG: return Plain(ins, "log2($0)", 'F', 1);
		case SQRT: return Plain(ins, "sqrt($0)", 'F', 1);
		case RSQ: return Plain(ins, "inversesqrt($0)", 'F', 1);
		case FRC: return Plain(ins, "fract($0)", 'F', 1);
		case ROUND_NI: return Plain(ins, "floor($0)", 'F', 1);
		case ROUND_PI: return Plain(ins, "ceil($0)", 'F', 1);
		case ROUND_Z: return Plain(ins, "trunc($0)", 'F', 1);
		case ROUND_NE: return Plain(ins, "roundEven($0)", 'F', 1);
		case DP2: return Dot(ins, 2);
		case DP3: return Dot(ins, 3);
		case DP4: return Dot(ins, 4);
		case LT: return Compare(ins, 'F', "<", "lessThan");
		case GE: return Compare(ins, 'F', ">=", "greaterThanEqual");
		case EQ: return Compare(ins, 'F', "==", "equal");
		case NE: return Compare(ins, 'F', "!=", "notEqual");
		case IEQ: return Compare(ins, 'I', "==", "equal");
		case INE: return Compare(ins, 'I', "!=", "notEqual");
		case ILT: return Compare(ins, 'I', "<", "lessThan");
		case IGE: return Compare(ins, 'I', ">=", "greaterThanEqual");
		case ULT: return Compare(ins, 'U', "<", "lessThan");
		case UGE: return Compare(ins, 'U', ">=", "greaterThanEqual");
		case AND: return Plain(ins, "$0 & $1", 'U', 2);
		case OR: return Plain(ins, "$0 | $1", 'U', 2);
		case XOR: return Plain(ins, "$0 ^ $1", 'U', 2);
		case NOT: return Plain(ins, "~$0", 'U', 1);
		case IADD: return Plain(ins, "$0 + $1", 'U', 2);
		case IMAD: return Plain(ins, "$0 * $1 + $2", 'U', 3);
		case INEG: return Plain(ins, "-$0", 'U', 1);
		case UMIN: return Plain(ins, "min($0, $1)", 'U', 2);
		case UMAX: return Plain(ins, "max($0, $1)", 'U', 2);
		case IMUL: {
			if (!need(4) || o[0].kind != NUL)
				return Fail("imul with a high half");
			Instr low = ins;
			low.ops.erase(low.ops.begin());
			return Plain(low, "$0 * $1", 'U', 2);
		}
		case ISHL: return Shift(ins, 'U', "<<");
		case USHR: return Shift(ins, 'U', ">>");
		case ISHR: return Shift(ins, 'I', ">>");
		case ITOF:
		case UTOF:
			if (need(2)) {
				const Comps idxs = Mask(o[0]);
				Assign(o[0], Type('F', (int)idxs.size()) + "(" + Src(o[1], idxs, ins.op == ITOF ? 'I' : 'U') + ")");
			}
			return;
		case FTOU: return Helper(ins, "ftou", 'F', 'U', 1);
		case FTOI: return Helper(ins, "ftoi", 'F', 'I', 1);
		case UBFE: return Helper(ins, "ubfe", 'U', 'U', 3);
		case BFI: return Helper(ins, "bfi", 'U', 'U', 4);
		case MOVC:
			if (need(4)) {
				const Comps idxs = Mask(o[0]);
				const int n = (int)idxs.size();
				const Str c = Src(o[1], idxs, 'U');
				Str e = "mix(" + Src(o[3], idxs, 'F') + ", " + Src(o[2], idxs, 'F') + ", " + (n == 1 ? c + " != 0u" : "notEqual(" + c + ", " + Type('U', n) + "(0u))") + ")";
				Assign(o[0], ins.sat ? "clamp(" + e + ", 0.0, 1.0)" : e);
			}
			return;
		case SAMPLE_L:
			if (need(5) && o[2].kind == TEX && o[3].kind == SAMP && ins.dim == 3) {
				Str call = PairName(o[2].num, o[3].num) + ", " + Src(o[1], { 0, 1 }, 'F') + ", " + Src(o[4], { 0 }, 'F');
				if (ins.haveOffset)
					call = "textureLodOffset(" + call + F(", ivec2(%d, %d))", ins.offset[0], ins.offset[1]);
				else
					call = "textureLod(" + call + ")";
				return Texture(o[0], o[2], call);
			}
			return Fail("sample_l");
		case LD:
			if (need(3) && o[2].kind == TEX && ins.dim == 3) {
				helpers_.insert(F("ld_t%d", o[2].num));
				Str p = Src(o[1], { 0, 1 }, 'I');
				if (ins.haveOffset)
					p += F(" + ivec2(%d, %d)", ins.offset[0], ins.offset[1]);
				return Texture(o[0], o[2], F("dx_ld_t%d(", o[2].num) + p + ", " + Src(o[1], { 3 }, 'I') + ")");
			}
			return Fail("ld");
		case RESINFO: return ResInfo(ins);
		case STORE_UAV:
			if (need(3) && o[0].kind == UAV && o[0].sel == Comps{ 0, 1, 2, 3 }) {
				helpers_.insert(F("store_u%d", o[0].num));
				return Line(F("dx_store_u%d(ivec2(", o[0].num) + Src(o[1], { 0, 1 }, 'U') + "), " + Src(o[2], { 0, 1, 2, 3 }, 'F') + ");");
			}
			return Fail("store_uav_typed");
		case LD_STRUCTURED:
			if (need(4) && o[3].kind == TGSM && tgsm_.count(o[3].num) && o[3].sel.size() == 4) {
				helpers_.insert(F("g%d", o[3].num));
				const Str at = F("dx_g%d_load(", o[3].num) + Src(o[1], { 0 }, 'U') + ", " + Src(o[2], { 0 }, 'U');
				std::vector<Str> parts;
				for (int k : Mask(o[0]))
					parts.push_back(at + F(", %du)", o[3].sel[k]));
				return Assign(o[0], Join('U', parts), 'U');
			}
			return Fail("ld_structured");
		case STORE_STRUCTURED:
			if (need(4) && o[0].kind == TGSM && tgsm_.count(o[0].num)) {
				const Comps mask = o[0].sel.empty() ? Comps{ 0, 1, 2, 3 } : o[0].sel;
				const Str i = Src(o[1], { 0 }, 'U'), at = Src(o[2], { 0 }, 'U'), v = Src(o[3], mask, 'U');
				const Str store = F("dx_g%d_store(", o[0].num);
				helpers_.insert(F("g%d", o[0].num));
				if (mask.size() == 1)
					return Line(store + i + ", " + at + F(", %du, ", mask[0]) + v + ");");
				Str s = "{ " + Type('U', (int)mask.size()) + " v = " + v + "; uint i = " + i + "; uint o = " + at + ";";
				for (size_t j = 0; j < mask.size(); j++)
					s += " " + store + F("i, o, %du, v.%c);", mask[j], XYZW[j]);
				return Line(s + " }");
			}
			return Fail("store_structured");
		case SYNC:
			if (!ins.sync || depth_ != 1)
				return Fail("a barrier");
			return Line("barrier();");
		case IF:
			if (need(1)) {
				Line("if (" + Src(o[0], { 0 }, 'U') + (ins.nonZero ? " != 0u) {" : " == 0u) {"));
				depth_++;
			}
			return;
		case ELSE:
		case ENDIF:
			if (depth_ < 2)
				return Fail("else or endif without if");
			depth_--;
			Line(ins.op == ELSE ? "} else {" : "}");
			depth_ += ins.op == ELSE;
			return;
		case RET:
			if (depth_ == 1 && &ins == &instrs_.back())
				return;
			if (synced_)
				return Fail("a return before the end");
			return Line("return;");
		default:
			Fail(F("instruction %d", ins.op));
		}
	}

	// ---- The whole text.

	bool Has(const Str &helper) const { return helpers_.count(helper) != 0; }

	void Vectors(Str &s, const char *name, char ret, char arg, int args) {
		for (int n = 2; n <= 4; n++) {
			if (!Has(F("%s%d", name, n)))
				continue;
			s += Type(ret, n) + " dx_" + name + "(";
			for (int a = 0; a < args; a++)
				s += (a ? ", " : "") + Type(arg, n) + F(" a%d", a);
			s += ") { return " + Type(ret, n) + "(";
			for (int c = 0; c < n; c++) {
				s += F("%sdx_%s(", c ? ", " : "", name);
				for (int a = 0; a < args; a++)
					s += F("%sa%d.%c", a ? ", " : "", a, XYZW[c]);
				s += ")";
			}
			s += "); }\n";
		}
	}

	Str Helpers() {
		Str s;
		const auto any = [&](const char *name) {
			for (int n = 1; n <= 4; n++) {
				if (Has(F("%s%d", name, n)))
					return true;
			}
			return false;
		};
		if (Has("mask1"))
			s += "uint dx_mask(bool b) { return b ? 0xffffffffu : 0u; }\n";
		for (int n = 2; n <= 4; n++) {
			if (Has(F("mask%d", n)))
				s += F("uvec%d dx_mask(bvec%d b) { return mix(uvec%d(0u), uvec%d(0xffffffffu), b); }\n", n, n, n, n);
		}
		if (any("ftou")) {
			s += "uint dx_ftou(float f) { return f >= 4294967296.0 ? 0xffffffffu : (f > 0.0 ? uint(f) : 0u); }\n";
			Vectors(s, "ftou", 'U', 'F', 1);
		}
		if (any("ftoi")) {
			s += "int dx_ftoi(float f) { return f >= 2147483648.0 ? 2147483647 : (f <= -2147483648.0 ? int(0x80000000u) : (f == f ? int(f) : 0)); }\n";
			Vectors(s, "ftoi", 'I', 'F', 1);
		}
		if (any("ubfe")) {
			s += "uint dx_ubfe(uint width, uint offset, uint v)\n{\n    width &= 31u;\n    offset &= 31u;\n    if (width == 0u) return 0u;\n"
				"    if (width + offset < 32u) return (v << (32u - (width + offset))) >> (32u - width);\n    return v >> offset;\n}\n";
			Vectors(s, "ubfe", 'U', 'U', 3);
		}
		if (any("bfi")) {
			s += "uint dx_bfi(uint width, uint offset, uint ins, uint base)\n{\n    width &= 31u;\n    offset &= 31u;\n"
				"    uint mask = ((1u << width) - 1u) << offset;\n    return ((ins << offset) & mask) | (base & ~mask);\n}\n";
			Vectors(s, "bfi", 'U', 'U', 4);
		}
		// What's outside a buffer or a texture reads 0 and isn't written, as in D3D.
		if (body_.find("dx_icb(") != Str::npos)
			s += F("uvec4 dx_icb(uint i) { return i < %uu ? icb[i] : uvec4(0u); }\n", (unsigned)(icb_.size() / 4));
		for (int t : textures_) {
			if (!Has(F("ld_t%d", t)))
				continue;
			const Str name = AnySamplerOf(t);
			s += F("vec4 dx_ld_t%d(ivec2 p, int lod)\n{\n", t);
			s += "    if (uint(lod) >= uint(textureQueryLevels(" + name + "))) return vec4(0.0);\n";
			s += "    if (any(greaterThanEqual(uvec2(p), uvec2(textureSize(" + name + ", lod))))) return vec4(0.0);\n";
			s += "    return texelFetch(" + name + ", p, lod);\n}\n";
		}
		for (int u : uavs_) {
			if (Has(F("store_u%d", u)))
				s += F("void dx_store_u%d(ivec2 p, vec4 v)\n{\n    if (all(lessThan(uvec2(p), uvec2(imageSize(u%d))))) imageStore(u%d, p, v);\n}\n", u, u, u);
		}
		for (const auto &[g, size] : tgsm_) {
			if (!Has(F("g%d", g)))
				continue;
			const int words = size.first / 4, count = size.second;
			s += F("uint dx_g%d_load(uint index, uint offset, uint k)\n{\n    uint w = (offset >> 2) + k;\n", g);
			s += F("    return index < %du && w < %du ? g%d[index * %du + w] : 0u;\n}\n", count, words, g, words);
			s += F("void dx_g%d_store(uint index, uint offset, uint k, uint v)\n{\n    uint w = (offset >> 2) + k;\n", g);
			s += F("    if (index < %du && w < %du) g%d[index * %du + w] = v;\n}\n", count, words, g, words);
		}
		return s;
	}

	Str Format(int u) const {
		const Str key = F("u%d=", u);
		const size_t at = formats_.find(key);
		if (at == Str::npos)
			return "";
		const size_t from = at + key.size();
		return ", " + formats_.substr(from, formats_.find(',', from) - from);
	}

	Str Finish() {
		Str s = "#version 450\n";
		s += F("layout(local_size_x = %u, local_size_y = %u, local_size_z = %u) in;\n", group_[0], group_[1], group_[2]);
		int number = 0;
		for (const auto &[index, regs] : cbs_) {
			s += F("layout(set = 0, binding = %d, std140) uniform Cb%d {\n", number++, index);
			for (const Member &m : cbMembers_[index])
				s += F("    layout(offset = %d) %s m%d;\n", m.offset, Type(m.base, m.comps).c_str(), m.offset);
			s += F("} cb%d;\n", index);
		}
		number = std::max(number, 1);
		for (const auto &p : pairs_)
			s += F("layout(set = 0, binding = %d) uniform sampler2D %s;\n", number++, PairName(p.first, p.second).c_str());
		for (int u : usedUavs_)
			s += F("layout(set = 0, binding = %d%s) uniform writeonly image2D u%d;\n", number++, Format(u).c_str(), u);
		for (const auto &[g, size] : tgsm_)
			s += F("shared uint g%d[%d];\n", g, size.first / 4 * size.second);
		if (!icb_.empty()) {
			const unsigned rows = (unsigned)icb_.size() / 4;
			s += F("const uvec4 icb[%u] = uvec4[%u](\n", rows, rows);
			for (unsigned r = 0; r < rows; r++)
				s += F("    uvec4(0x%08xu, 0x%08xu, 0x%08xu, 0x%08xu)%s\n", icb_[r * 4], icb_[r * 4 + 1], icb_[r * 4 + 2], icb_[r * 4 + 3], r + 1 < rows ? "," : "");
			s += ");\n";
		}
		s += Helpers();
		s += "void main()\n{\n";
		for (int k = 0; k < temps_; k++)
			s += (k % 8 == 0 ? "    vec4 " : " ") + F("r%d", k) + (k % 8 == 7 || k + 1 == temps_ ? ";\n" : ",");
		return s + body_ + "}\n";
	}

	Reader file_, code_;
	Str formats_, error_, body_;
	std::map<int, std::vector<Member>> cbMembers_;
	std::map<int, int> cbs_;
	std::set<int> samplers_, usedUavs_;
	std::vector<int> textures_, uavs_;
	std::map<int, std::pair<int, int>> tgsm_;  // bytes of one, how many
	std::vector<uint32_t> icb_;
	std::vector<Instr> instrs_;
	std::vector<std::pair<int, int>> pairs_;
	std::set<Str> helpers_;
	uint32_t group_[3]{};
	int temps_ = 0, depth_ = 1;
	bool synced_ = false;
};

struct Known { int id; const char *formats, *sha256; };
const Known KNOWN[] = {
	{ 401, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8,u4=rgba8,u5=rgba8,u6=rgba8,u7=rgba8",
		"55b499cf673031430f53e05bffc54c0b6cff47bc14161e47b4c86c3f2f509652" },
	{ 402, "u0=rgba8,u1=rgba8,u2=rgba8",
		"c90e8da0ce7053c306785358638134d5e7d9b89d334c8c95af72fc547eb169e3" },
	{ 403, "u0=r16f,u1=r16f",
		"36a7649a3d8f87a1f2cb3165b0336a775e7fdf24a393400783196b9cf517d366" },
	{ 404, "u0=rgba8",
		"8e3c2b03bacc9722ea049108154b733b44746ba1e158da4c6a0109df8b05d8a9" },
	{ 405, "u0=rgba8,u1=rgba8,u2=rgba8",
		"5eab20e7940fef0ad155acae7f61c23b6d0939a1571caefe65ed620a2fb352a6" },
	{ 406, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"0ac7f43b1cd6aa2e532af807a52cfadd6011a34a751d507a9f8396fabecca008" },
	{ 407, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"43b332d4043c1de360d61e76b10a03ca72f05723bd4e88c9a19113eeff9bdc3d" },
	{ 408, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"4c37e80a4927a9208f680c5ed94bd227da60102f9bebb639e9db44ef2cb2b07f" },
	{ 409, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"8514573c6508c315828ba72289fbcc3b0edc5e345355e5aea8ac07224e8cf7ee" },
	{ 410, "u0=rg16f",
		"36568964532d1c0cffd7354a028da87231796d06810150a750774987a0e739c2" },
	{ 411, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"046743052faaeba710454eb96ef9d7363367be32ff3cefcb3aad34e626b24580" },
	{ 412, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"45762e02c08be969aeb5a5a048ead157ccfaf85e905baa03b2c60a09b101dc00" },
	{ 413, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"148c26b6c321df77fadb4543cc14f99a3134f5066445d60cef689e2a7bdc19e0" },
	{ 414, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"4c59e1d5b277ce2049822dcd0b924e7b4d93ba83b3208a5e63305145f61b7945" },
	{ 415, "u0=rg16f",
		"06db879865f2bdb3cfaeb8e3aef797d7d8893e53590a3ce936b20cd53d5d3cf2" },
	{ 416, "u0=rgba8,u1=rgba8",
		"56c419a4055a3b8a36ebaf1b69fa4c37f61e72b80ee777139d172e465ab55b5f" },
	{ 417, "u0=rgba8,u1=rgba8",
		"56dc4b1552f346a3406afbbd141ba4c88350815d018530cb81deab933f6c78b4" },
	{ 418, "u0=rgba8,u1=rgba8",
		"3a9861757d338780bf4df9dc34badaa97370912d0d1a59d50317975d18259503" },
	{ 419, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"23a88e8614d5efa6bf359fcd4fd2a9a105b725764b343e54efd65517af729dfe" },
	{ 420, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"331faac2d47a74afd856ac4dd6afde7f0633593945dbcd0f33096bb3a2bab979" },
	{ 421, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"f2ded4dba82c87cc76e2698fe47ab079ed90e6ca8af67f4af939262bdeadd646" },
	{ 422, "u0=rgba8,u1=rgba8",
		"b45a6b1ddfa890d7b78900ef3c055004594545fa7a9ed3945c4834bb8bd6ac7b" },
	{ 423, "u0=rgba8,u1=rgba8",
		"cdd78184a6f044f36d4b5913e3d1582c11b0e3512743d160d5f63fb5df8287ee" },
	{ 424, "u0=rgba8,u1=rgba8",
		"401832893d714e64aba5ed6256c8cb911645502f9cd996c85a11c9b5b8acb509" },
	{ 425, "u0=rgba8,u1=rgba8",
		"0e8738ec99232ec70f62fab47151d301a7908a23ac83ae388972f76d2ec5fce4" },
	{ 426, "u0=r16f,u1=r16f",
		"379b4b8db80ec031a6abb1c5d003f62df7a66b1869851b203495eb0ba9d6c6c6" },
	{ 427, "u0=rgba8,u1=rgba8",
		"c228233d8b640093bbda7ac07ec9f0f19f2835cd00663534f19203233033ca21" },
	{ 428, "u0=rgba8,u1=rgba8",
		"1d8bc18579e8035421005a1c41798d0efebc7fcc29966578ed1bc3715d69e94c" },
	{ 429, "u0=rgba8,u1=rgba8",
		"9c2b19b22736870781f27035c74c5c27a7599a81b11e6fdb23f3439e290b0c33" },
	{ 430, "u0=rgba8,u1=rgba8",
		"1429cd0454fa6175533497f3580ee62b110ee99f969c3d768589dd1bac54f013" },
	{ 431, "u0=r8,u1=r16f",
		"2a415e07a310330a948d61ef7702978dadbf1e856eb3d5880572be4f80625245" },
	{ 432, "u0=rgba8,u1=rgba8,u2=rgba8,u3=rgba8",
		"d4853d387c370dee2b3069bf4b9165f1054799dc5167323ab744b81c67a9e735" },
};

Str Sha256(const uint8_t *data, size_t size) {
	sha256_context c;
	uint8_t digest[32];
	sha256_starts(&c);
	sha256_update(&c, data, (uint32_t)size);
	sha256_finish(&c, digest);
	Str s;
	for (uint8_t b : digest)
		s += F("%02x", b);
	return s;
}

// The RCDATA resources of a Windows DLL. Only read: nothing of it runs.
std::multimap<int, std::pair<const uint8_t *, size_t>> Resources(const std::vector<uint8_t> &file) {
	std::multimap<int, std::pair<const uint8_t *, size_t>> out;
	Reader r;
	r.data = file.data();
	r.size = file.size();
	const size_t pe = r.U32(0x3c);
	if (r.bad || r.U16(0) != 0x5a4d || r.U32(pe) != 0x4550)
		return out;
	const size_t opt = pe + 24, table = opt + r.U16(pe + 20);
	const int sections = r.U16(pe + 6);
	const uint32_t rva = r.U32(opt + (r.U16(opt) == 0x20b ? 112 : 96) + 16);
	const auto place = [&](uint32_t at, uint32_t size) -> size_t {
		for (int i = 0; i < sections; i++) {
			const size_t s = table + i * 40;
			const uint32_t va = r.U32(s + 12), rawSize = r.U32(s + 16), raw = r.U32(s + 20);
			if (at >= va && (uint64_t)at - va + size <= rawSize && (uint64_t)raw + (at - va) + size <= file.size())
				return raw + (size_t)(at - va);
		}
		return 0;
	};
	const size_t base = place(rva, 16);
	if (!rva || !base)
		return out;
	const auto each = [&](size_t dir, const std::function<void(uint32_t id, uint32_t to)> &fn) {
		const int count = r.U16(dir + 12) + r.U16(dir + 14);
		for (int i = 0; i < count && !r.bad; i++)
			fn(r.U32(dir + 16 + i * 8), r.U32(dir + 20 + i * 8));
	};
	constexpr uint32_t DIR = 0x80000000u;
	each(base, [&](uint32_t type, uint32_t names) {
		if (type != 10 || !(names & DIR))
			return;
		each(base + (names & ~DIR), [&](uint32_t id, uint32_t languages) {
			if ((id & DIR) || !(languages & DIR))
				return;
			each(base + (languages & ~DIR), [&](uint32_t, uint32_t leaf) {
				if (leaf & DIR)
					return;
				const uint32_t size = r.U32(base + leaf + 4);
				const size_t at = place(r.U32(base + leaf), size);
				if (at)
					out.insert({ (int)id, { file.data() + at, size } });
			});
		});
	});
	return out;
}

}  // namespace

bool LsfgTranslate(const uint8_t *dxbc, size_t size, const char *formats, std::string *glsl, std::string *error) {
	return Translator(dxbc, size, formats).Run(glsl, error);
}

bool LsfgReadDll(const std::string &path, std::map<int, std::string> *glsl, std::string *error) {
	std::vector<uint8_t> file;
	if (FILE *f = fopen(path.c_str(), "rb")) {
		fseek(f, 0, SEEK_END);
		const long size = ftell(f);
		fseek(f, 0, SEEK_SET);
		if (size > 0 && size < 256 * 1024 * 1024) {
			file.resize(size);
			if (fread(file.data(), 1, size, f) != (size_t)size)
				file.clear();
		}
		fclose(f);
	}
	if (file.empty()) {
		*error = "it needs your own Lossless.dll, from Lossless Scaling on Steam, at " + path;
		return false;
	}
	const auto resources = Resources(file);
	for (const Known &known : KNOWN) {
		const auto range = resources.equal_range(known.id);
		auto hit = range.first;
		while (hit != range.second && Sha256(hit->second.first, hit->second.second) != known.sha256)
			++hit;
		if (hit == range.second) {
			*error = "this Lossless.dll is another version. It takes the one with LSFG 4.0, file version 3.3.0.0";
			return false;
		}
		std::string why;
		if (!LsfgTranslate(hit->second.first, hit->second.second, known.formats, &(*glsl)[known.id], &why)) {
			*error = F("shader %d: ", known.id) + why;
			return false;
		}
	}
	return true;
}
