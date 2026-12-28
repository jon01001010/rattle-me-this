/* NEos's nb/nb_interp.c at c4f3f424 (branch claude/nb64): its cases 81 to 149, as they are. */
            case 81: { /* lextend_s: i32 -> i64 (sign) */
                NEED(1);
                int64_t x = (int64_t)POP();
                PUSH((int32_t)(uint32_t)(uint64_t)x);
                PUSH((int32_t)(uint32_t)((uint64_t)x >> 32));
                break;
            }
            case 82: { /* lextend_u: i32 -> i64 (zero) */
                NEED(1);
                uint64_t x = (uint32_t)POP();
                PUSH((int32_t)(uint32_t)x);
                PUSH((int32_t)(uint32_t)(x >> 32));
                break;
            }
            case 83: { /* lwrap: i64 -> i32 (low half) */
                NEED(2);
                int32_t hi = POP(), lo = POP(); (void)hi;
                PUSH(lo);
                break;
            }
            case 84: case 85: case 86: { /* ladd / lsub / lmul */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t a = ((uint64_t)(uint32_t)ahi << 32) | (uint32_t)alo;
                uint64_t b = ((uint64_t)(uint32_t)bhi << 32) | (uint32_t)blo;
                uint64_t r = (op == 84) ? a + b : (op == 85) ? a - b : a * b;
                PUSH((int32_t)(uint32_t)r);
                PUSH((int32_t)(uint32_t)(r >> 32));
                break;
            }
            case 87: { /* leqz: i64 == 0 -> i32 */
                NEED(2);
                int32_t hi=POP(), lo=POP();
                PUSH((hi == 0 && lo == 0) ? 1 : 0);
                break;
            }
            case 88: case 89: { /* leq / llt_s -> i32 */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t a = ((uint64_t)(uint32_t)ahi << 32) | (uint32_t)alo;
                uint64_t b = ((uint64_t)(uint32_t)bhi << 32) | (uint32_t)blo;
                int r = (op == 88) ? (a == b)
                                   : ((int64_t)a < (int64_t)b);
                PUSH(r);
                break;
            }

            case 90: case 91: case 92: case 93: { /* ldiv_s/u lrem_s/u */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t ua = ((uint64_t)(uint32_t)ahi << 32) | (uint32_t)alo;
                uint64_t ub = ((uint64_t)(uint32_t)bhi << 32) | (uint32_t)blo;
                if (ub == 0) {
                    snprintf(trap_msg, trap_msg_sz, "%s: div by zero", f->name);
                    trap = 1; goto done;
                }
                uint64_t r;
                if (op == 90) { /* div_s */
                    if ((int64_t)ua == INT64_MIN && (int64_t)ub == -1) {
                        snprintf(trap_msg, trap_msg_sz, "%s: integer overflow", f->name);
                        trap = 1; goto done;
                    }
                    r = (uint64_t)((int64_t)ua / (int64_t)ub);
                } else if (op == 91) r = ua / ub;                 /* div_u */
                else if (op == 92) r = ((int64_t)ub == -1) ? 0
                                       : (uint64_t)((int64_t)ua % (int64_t)ub); /* rem_s */
                else r = ua % ub;                                 /* rem_u */
                PUSH((int32_t)(uint32_t)r);
                PUSH((int32_t)(uint32_t)(r >> 32));
                break;
            }
            case 94: case 95: case 96: { /* land / lor / lxor */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t a = ((uint64_t)(uint32_t)ahi << 32) | (uint32_t)alo;
                uint64_t b = ((uint64_t)(uint32_t)bhi << 32) | (uint32_t)blo;
                uint64_t r = (op == 94) ? (a & b) : (op == 95) ? (a | b) : (a ^ b);
                PUSH((int32_t)(uint32_t)r);
                PUSH((int32_t)(uint32_t)(r >> 32));
                break;
            }
            case 97: case 98: case 99: case 100: case 101: { /* lshl lshr_s lshr_u lrotl lrotr */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t a = ((uint64_t)(uint32_t)ahi << 32) | (uint32_t)alo;
                uint64_t b = ((uint64_t)(uint32_t)bhi << 32) | (uint32_t)blo;
                unsigned n = (unsigned)(b & 63);
                uint64_t r;
                if (op == 97)      r = a << n;
                else if (op == 98) r = (uint64_t)((int64_t)a >> n);
                else if (op == 99) r = a >> n;
                else if (op == 100) r = n ? (a << n) | (a >> (64 - n)) : a;  /* rotl */
                else                r = n ? (a >> n) | (a << (64 - n)) : a;  /* rotr */
                PUSH((int32_t)(uint32_t)r);
                PUSH((int32_t)(uint32_t)(r >> 32));
                break;
            }
            case 102: case 103: case 104: { /* lclz lctz lpopcnt -> i64 count */
                NEED(2);
                int32_t hi=POP(), lo=POP();
                uint64_t a = ((uint64_t)(uint32_t)hi << 32) | (uint32_t)lo;
                uint64_t r;
                if (op == 102)      r = a ? (uint64_t)__builtin_clzll(a) : 64;
                else if (op == 103) r = a ? (uint64_t)__builtin_ctzll(a) : 64;
                else                r = (uint64_t)__builtin_popcountll(a);
                PUSH((int32_t)(uint32_t)r);
                PUSH((int32_t)(uint32_t)(r >> 32));
                break;
            }
            case 105: case 106: case 107: case 108:
            case 109: case 110: case 111: case 112: { /* lne lgt_s lle_s lge_s llt_u lgt_u lle_u lge_u */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t a = ((uint64_t)(uint32_t)ahi << 32) | (uint32_t)alo;
                uint64_t b = ((uint64_t)(uint32_t)bhi << 32) | (uint32_t)blo;
                int r;
                switch (op) {
                    case 105: r = (a != b); break;
                    case 106: r = ((int64_t)a >  (int64_t)b); break;
                    case 107: r = ((int64_t)a <= (int64_t)b); break;
                    case 108: r = ((int64_t)a >= (int64_t)b); break;
                    case 109: r = (a <  b); break;
                    case 110: r = (a >  b); break;
                    case 111: r = (a <= b); break;
                    default:  r = (a >= b); break;
                }
                PUSH(r);
                break;
            }

            /* nb64: f64 (double). Two cells = the IEEE-754 bit pattern,
             * low then high. NaN results are canonicalized to
             * 0x7FF8000000000000 to match f64.nb. */
            case 120: case 121: case 122: case 123: { /* dadd dsub dmul ddiv */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t ab=((uint64_t)(uint32_t)ahi<<32)|(uint32_t)alo;
                uint64_t bb=((uint64_t)(uint32_t)bhi<<32)|(uint32_t)blo;
                double a, b; memcpy(&a,&ab,8); memcpy(&b,&bb,8);
                double r = (op==120)?a+b : (op==121)?a-b : (op==122)?a*b : a/b;
                uint64_t rb; if (r!=r) rb=0x7FF8000000000000ULL; else memcpy(&rb,&r,8);
                PUSH((int32_t)(uint32_t)rb); PUSH((int32_t)(uint32_t)(rb>>32));
                break;
            }
            case 124: { /* dneg: flip the sign bit (payload kept) */
                NEED(2); int32_t hi=POP(), lo=POP();
                PUSH(lo); PUSH(hi ^ (int32_t)0x80000000);
                break;
            }
            case 125: { /* dabs: clear the sign bit */
                NEED(2); int32_t hi=POP(), lo=POP();
                PUSH(lo); PUSH(hi & (int32_t)0x7FFFFFFF);
                break;
            }
            case 126: { /* dsqrt */
                NEED(2); int32_t hi=POP(), lo=POP();
                uint64_t ab=((uint64_t)(uint32_t)hi<<32)|(uint32_t)lo;
                double a; memcpy(&a,&ab,8);
                double r = __builtin_sqrt(a);
                uint64_t rb; if (r!=r) rb=0x7FF8000000000000ULL; else memcpy(&rb,&r,8);
                PUSH((int32_t)(uint32_t)rb); PUSH((int32_t)(uint32_t)(rb>>32));
                break;
            }
            case 127: case 128: { /* dmin dmax (WASM: NaN->canonical, -0<+0) */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t ab=((uint64_t)(uint32_t)ahi<<32)|(uint32_t)alo;
                uint64_t bb=((uint64_t)(uint32_t)bhi<<32)|(uint32_t)blo;
                double a, b; memcpy(&a,&ab,8); memcpy(&b,&bb,8);
                uint64_t rb;
                if (a!=a || b!=b) rb=0x7FF8000000000000ULL;
                else if (a==0.0 && b==0.0) {
                    int as=(int)(ab>>63), bs=(int)(bb>>63);
                    if (op==127) rb = (as||bs) ? 0x8000000000000000ULL : 0; /* min prefers -0 */
                    else         rb = (as&&bs) ? 0x8000000000000000ULL : 0; /* max prefers +0 */
                } else { double r = (op==127) ? (a<b?a:b) : (a>b?a:b); memcpy(&rb,&r,8); }
                PUSH((int32_t)(uint32_t)rb); PUSH((int32_t)(uint32_t)(rb>>32));
                break;
            }
            case 129: case 130: case 131: case 132: case 133: case 134: {
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP();
                uint64_t ab=((uint64_t)(uint32_t)ahi<<32)|(uint32_t)alo;
                uint64_t bb=((uint64_t)(uint32_t)bhi<<32)|(uint32_t)blo;
                double a, b; memcpy(&a,&ab,8); memcpy(&b,&bb,8);
                int r;
                switch (op) {
                    case 129: r = (a == b); break;
                    case 130: r = (a != b); break;
                    case 131: r = (a <  b); break;
                    case 132: r = (a >  b); break;
                    case 133: r = (a <= b); break;
                    default:  r = (a >= b); break;
                }
                PUSH(r);
                break;
            }
            case 135: case 136: case 137: case 138: { /* dfloor dceil dtrunc dnearest */
                NEED(2); int32_t hi=POP(), lo=POP();
                uint64_t ab=((uint64_t)(uint32_t)hi<<32)|(uint32_t)lo;
                double a; memcpy(&a,&ab,8);
                double r = (op==135)?__builtin_floor(a) : (op==136)?__builtin_ceil(a)
                         : (op==137)?__builtin_trunc(a) : __builtin_rint(a);
                uint64_t rb; if (r!=r) rb=0x7FF8000000000000ULL; else memcpy(&rb,&r,8);
                PUSH((int32_t)(uint32_t)rb); PUSH((int32_t)(uint32_t)(rb>>32));
                break;
            }
            case 139: { /* dcopysign: |a| with b's sign (bitwise) */
                NEED(4);
                int32_t bhi=POP(), blo=POP(), ahi=POP(), alo=POP(); (void)blo;
                PUSH(alo);
                PUSH((ahi & (int32_t)0x7FFFFFFF) | (bhi & (int32_t)0x80000000));
                break;
            }
            case 140: case 141: { /* i2d_s / i2d_u */
                NEED(1); int32_t v=POP();
                double r = (op==140) ? (double)v : (double)(uint32_t)v;
                uint64_t rb; memcpy(&rb,&r,8);
                PUSH((int32_t)(uint32_t)rb); PUSH((int32_t)(uint32_t)(rb>>32));
                break;
            }
            case 142: case 143: { /* d2i_s / d2i_u (trunc_sat) */
                NEED(2); int32_t hi=POP(), lo=POP();
                uint64_t ab=((uint64_t)(uint32_t)hi<<32)|(uint32_t)lo;
                double a; memcpy(&a,&ab,8);
                int32_t r;
                if (op==142) { /* signed */
                    if (a != a) r = 0;
                    else if (a >= 2147483648.0) r = INT32_MAX;
                    else if (a < -2147483648.0) r = INT32_MIN;
                    else r = (int32_t)a;
                } else { /* unsigned */
                    uint32_t u;
                    if (a != a) u = 0;
                    else if (a >= 4294967296.0) u = 0xFFFFFFFFu;
                    else if (a <= 0.0) u = 0;
                    else u = (uint32_t)a;
                    r = (int32_t)u;
                }
                PUSH(r);
                break;
            }
            case 144: case 145: { /* l2d_s / l2d_u (i64 -> f64, nearest-even) */
                NEED(2); int32_t hi=POP(), lo=POP();
                uint64_t ab=((uint64_t)(uint32_t)hi<<32)|(uint32_t)lo;
                double r = (op==144) ? (double)(int64_t)ab : (double)ab;
                uint64_t rb; memcpy(&rb,&r,8);
                PUSH((int32_t)(uint32_t)rb); PUSH((int32_t)(uint32_t)(rb>>32));
                break;
            }
            case 146: case 147: { /* d2l_s / d2l_u (trunc_sat -> i64) */
                NEED(2); int32_t hi=POP(), lo=POP();
                uint64_t ab=((uint64_t)(uint32_t)hi<<32)|(uint32_t)lo;
                double a; memcpy(&a,&ab,8);
                uint64_t r;
                if (op==146) { /* signed */
                    if (a != a) r = 0;
                    else if (a >= 9223372036854775808.0) r = (uint64_t)INT64_MAX;
                    else if (a < -9223372036854775808.0) r = (uint64_t)INT64_MIN;
                    else r = (uint64_t)(int64_t)a;
                } else { /* unsigned */
                    if (a != a) r = 0;
                    else if (a >= 18446744073709551616.0) r = 0xFFFFFFFFFFFFFFFFULL;
                    else if (a <= 0.0) r = 0;
                    else r = (uint64_t)a;
                }
                PUSH((int32_t)(uint32_t)r); PUSH((int32_t)(uint32_t)(r>>32));
                break;
            }
            case 148: { /* f2d: f32 -> f64 (promote) */
                NEED(1); int32_t fb=POP();
                float fv; memcpy(&fv,&fb,4);
                double r = (double)fv;
                uint64_t rb; if (r!=r) rb=0x7FF8000000000000ULL; else memcpy(&rb,&r,8);
                PUSH((int32_t)(uint32_t)rb); PUSH((int32_t)(uint32_t)(rb>>32));
                break;
            }
            case 149: { /* d2f: f64 -> f32 (demote, nearest-even) */
                NEED(2); int32_t hi=POP(), lo=POP();
                uint64_t ab=((uint64_t)(uint32_t)hi<<32)|(uint32_t)lo;
                double a; memcpy(&a,&ab,8);
                float r = (float)a;
                int32_t rb; if (r!=r) rb=(int32_t)0x7FC00000; else memcpy(&rb,&r,4);
                PUSH(rb);
                break;
            }

