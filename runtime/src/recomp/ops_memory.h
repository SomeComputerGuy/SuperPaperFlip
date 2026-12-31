/* The instructions that access memory, as in ops.c, which includes this once for each way to do it: LD8 to LD64 and
 * ST8 to ST64 (PSQ_LD and PSQ_ST for pairs) access the guest address `ea`; MEMORY_OP names the function. An offset is
 * added to the register in 32 bits and wraps, as the console computes the address. OFFSET(register, offset) can do
 * without the wrapping where only memory is accessed: no memory is that near to either end of the addresses. */
#define EAD (A ? OFFSET(c->r[A], SIMM) : SIMM)
#define EAU (c->r[A] + SIMM)
#define EAX (RA0 + c->r[B])
#define EAUX (c->r[A] + c->r[B])
#define PSQ_OFF ((uint32_t)((int32_t)(w << 20) >> 20))
#define UPDATE(address, access) do { uint32_t ea = (address); access; c->r[A] = ea; } while (0)
#define SIGNED16(v) ((uint32_t)(int32_t)(int16_t)(v))
#ifdef LD8
#define LDF32(ea) ppc_lfs_value(LD32(ea))
#define LDF64(ea) u64_as_f64(LD64(ea))
#define SET_BOTH(value) do { double v = (value); F0(D) = v; F1(D) = v; } while (0)
MEMORY_OP(lwz) { UNUSED; c->r[D] = LD32(EAD); }
MEMORY_OP(lwzu) { UNUSED; UPDATE(EAU, c->r[D] = LD32(ea)); }
MEMORY_OP(lwzx) { UNUSED; c->r[D] = LD32(EAX); }
MEMORY_OP(lwzux) { UNUSED; UPDATE(EAUX, c->r[D] = LD32(ea)); }
MEMORY_OP(lbz) { UNUSED; c->r[D] = LD8(EAD); }
MEMORY_OP(lbzu) { UNUSED; UPDATE(EAU, c->r[D] = LD8(ea)); }
MEMORY_OP(lbzx) { UNUSED; c->r[D] = LD8(EAX); }
MEMORY_OP(lbzux) { UNUSED; UPDATE(EAUX, c->r[D] = LD8(ea)); }
MEMORY_OP(lhz) { UNUSED; c->r[D] = LD16(EAD); }
MEMORY_OP(lhzu) { UNUSED; UPDATE(EAU, c->r[D] = LD16(ea)); }
MEMORY_OP(lhzx) { UNUSED; c->r[D] = LD16(EAX); }
MEMORY_OP(lhzux) { UNUSED; UPDATE(EAUX, c->r[D] = LD16(ea)); }
MEMORY_OP(lha) { UNUSED; c->r[D] = SIGNED16(LD16(EAD)); }
MEMORY_OP(lhau) { UNUSED; UPDATE(EAU, c->r[D] = SIGNED16(LD16(ea))); }
MEMORY_OP(lhax) { UNUSED; c->r[D] = SIGNED16(LD16(EAX)); }
MEMORY_OP(lhaux) { UNUSED; UPDATE(EAUX, c->r[D] = SIGNED16(LD16(ea))); }
MEMORY_OP(lmw) { UNUSED; ADDRESS ea = EAD; for (uint32_t r = D; r < 32; r++) c->r[r] = LD32(ea + 4 * (r - D)); }
MEMORY_OP(lwbrx) { UNUSED; c->r[D] = __builtin_bswap32(LD32(EAX)); }
MEMORY_OP(lhbrx) { UNUSED; c->r[D] = __builtin_bswap16(LD16(EAX)); }
MEMORY_OP(lfs) { UNUSED; SET_BOTH(LDF32(EAD)); }
MEMORY_OP(lfsu) { UNUSED; UPDATE(EAU, SET_BOTH(LDF32(ea))); }
MEMORY_OP(lfsx) { UNUSED; SET_BOTH(LDF32(EAX)); }
MEMORY_OP(lfsux) { UNUSED; UPDATE(EAUX, SET_BOTH(LDF32(ea))); }
MEMORY_OP(lfd) { UNUSED; F0(D) = LDF64(EAD); }
MEMORY_OP(lfdu) { UNUSED; UPDATE(EAU, F0(D) = LDF64(ea)); }
MEMORY_OP(lfdx) { UNUSED; F0(D) = LDF64(EAX); }
MEMORY_OP(lfdux) { UNUSED; UPDATE(EAUX, F0(D) = LDF64(ea)); }
MEMORY_OP(psq_l) { UNUSED; PSQ_LD(D, A ? OFFSET(c->r[A], PSQ_OFF) : PSQ_OFF, (w >> 15) & 1, (w >> 12) & 7); }
MEMORY_OP(psq_lu) { UNUSED; UPDATE(c->r[A] + PSQ_OFF, PSQ_LD(D, ea, (w >> 15) & 1, (w >> 12) & 7)); }
MEMORY_OP(psq_lx) { UNUSED; PSQ_LD(D, EAX, (w >> 10) & 1, (w >> 7) & 7); }
MEMORY_OP(psq_lux) { UNUSED; UPDATE(EAUX, PSQ_LD(D, ea, (w >> 10) & 1, (w >> 7) & 7)); }
#undef LDF32
#undef LDF64
#undef SET_BOTH
#endif
MEMORY_OP(stw) { UNUSED; ST32(EAD, c->r[D]); }
MEMORY_OP(stwu) { UNUSED; UPDATE(EAU, ST32(ea, c->r[D])); }
MEMORY_OP(stwx) { UNUSED; ST32(EAX, c->r[D]); }
MEMORY_OP(stwux) { UNUSED; UPDATE(EAUX, ST32(ea, c->r[D])); }
MEMORY_OP(stb) { UNUSED; ST8(EAD, (uint8_t)c->r[D]); }
MEMORY_OP(stbu) { UNUSED; UPDATE(EAU, ST8(ea, (uint8_t)c->r[D])); }
MEMORY_OP(stbx) { UNUSED; ST8(EAX, (uint8_t)c->r[D]); }
MEMORY_OP(stbux) { UNUSED; UPDATE(EAUX, ST8(ea, (uint8_t)c->r[D])); }
MEMORY_OP(sth) { UNUSED; ST16(EAD, (uint16_t)c->r[D]); }
MEMORY_OP(sthu) { UNUSED; UPDATE(EAU, ST16(ea, (uint16_t)c->r[D])); }
MEMORY_OP(sthx) { UNUSED; ST16(EAX, (uint16_t)c->r[D]); }
MEMORY_OP(sthux) { UNUSED; UPDATE(EAUX, ST16(ea, (uint16_t)c->r[D])); }
MEMORY_OP(stmw) { UNUSED; ADDRESS ea = EAD; for (uint32_t r = D; r < 32; r++) ST32(ea + 4 * (r - D), c->r[r]); }
MEMORY_OP(stwbrx) { UNUSED; ST32(EAX, __builtin_bswap32(c->r[D])); }
MEMORY_OP(sthbrx) { UNUSED; ST16(EAX, __builtin_bswap16((uint16_t)c->r[D])); }
MEMORY_OP(stfs) { UNUSED; ST32(EAD, stfs_bits(F0(D))); }
MEMORY_OP(stfsu) { UNUSED; UPDATE(EAU, ST32(ea, stfs_bits(F0(D)))); }
MEMORY_OP(stfsx) { UNUSED; ST32(EAX, stfs_bits(F0(D))); }
MEMORY_OP(stfsux) { UNUSED; UPDATE(EAUX, ST32(ea, stfs_bits(F0(D)))); }
MEMORY_OP(stfd) { UNUSED; ST64(EAD, f64_as_u64(F0(D))); }
MEMORY_OP(stfdu) { UNUSED; UPDATE(EAU, ST64(ea, f64_as_u64(F0(D)))); }
MEMORY_OP(stfdx) { UNUSED; ST64(EAX, f64_as_u64(F0(D))); }
MEMORY_OP(stfdux) { UNUSED; UPDATE(EAUX, ST64(ea, f64_as_u64(F0(D)))); }
MEMORY_OP(stfiwx) { UNUSED; ST32(EAX, (uint32_t)f64_as_u64(F0(D))); }
MEMORY_OP(psq_st) { UNUSED; PSQ_ST(D, A ? OFFSET(c->r[A], PSQ_OFF) : PSQ_OFF, (w >> 15) & 1, (w >> 12) & 7); }
MEMORY_OP(psq_stu) { UNUSED; UPDATE(c->r[A] + PSQ_OFF, PSQ_ST(D, ea, (w >> 15) & 1, (w >> 12) & 7)); }
MEMORY_OP(psq_stx) { UNUSED; PSQ_ST(D, EAX, (w >> 10) & 1, (w >> 7) & 7); }
MEMORY_OP(psq_stux) { UNUSED; UPDATE(EAUX, PSQ_ST(D, ea, (w >> 10) & 1, (w >> 7) & 7)); }
#undef EAD
#undef OFFSET
#undef ADDRESS
#undef EAU
#undef EAX
#undef EAUX
#undef PSQ_OFF
#undef UPDATE
#undef SIGNED16
#undef MEMORY_OP
#undef LD8
#undef LD16
#undef LD32
#undef LD64
#undef PSQ_LD
#undef ST8
#undef ST16
#undef ST32
#undef ST64
#undef PSQ_ST
