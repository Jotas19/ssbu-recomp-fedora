/* Addresses in the game's main module that the runtime names, for each build of main it supports.
 *
 * The runtime was written against Super Smash Bros. Ultimate 13.0.4: every address in its code (and in its comments) is
 * a 13.0.4 address. GA(a) turns such an address into the one of the build this runtime is compiled for
 * (SSBU_GAME_VERSION: scripts/setup.py passes the version the convert step recognised; default 13.0.4 = unchanged).
 * GA is a constant expression, so it can stand in static initialisers and switch labels.
 *
 * 13.0.2 (Linux/Fedora port, 2026-10-15): the code of main is the 13.0.4 code moved by a few constant offsets
 * (13.0.4 - 13.0.2: 0 up to about 0x71017e0000, +0x20 to about 0x71022e8000, -0x250 around 0x71033de000..0x7103546000,
 * +0x400 from about 0x7103660000 to the end of the text); .rodata as far as the runtime reads it is unchanged and .data
 * / .bss are 0x1000 higher in 13.0.2 (its .rodata is one page longer). Each entry below was checked in the 13.0.2 code,
 * not derived from the offsets alone: function starts are lifted functions, return addresses follow a BL to the
 * expected target, landing pads are landing pads of the expected function, data addresses are read at the same
 * offsets by the same code (tools/port/ga_check.py repeats the checks on a dump). */
#ifndef SSBU_GAME_ADDR_H
#define SSBU_GAME_ADDR_H

#ifndef SSBU_GAME_VERSION
#define SSBU_GAME_VERSION 1304
#endif

#if SSBU_GAME_VERSION == 1302
#define GA(a) ((uint64_t)( \
    /* +0x400: memalign, free, zstd stream, Lua protected call / throw, setjmp / longjmp call sites, EH test functions */ \
    (a) == 0x710392dce0ULL ? 0x710392d8e0ULL : (a) == 0x710392e590ULL ? 0x710392e190ULL : \
    (a) == 0x71039a4040ULL ? 0x71039a3c40ULL : (a) == 0x71039a3e70ULL ? 0x71039a3a70ULL : \
    (a) == 0x71038faf00ULL ? 0x71038fab00ULL : (a) == 0x71038fae10ULL ? 0x71038faa10ULL : \
    (a) == 0x71038faf40ULL ? 0x71038fab40ULL : (a) == 0x71038fae7cULL ? 0x71038faa7cULL : \
    (a) == 0x71038697e0ULL ? 0x71038693e0ULL : (a) == 0x710386984cULL ? 0x710386944cULL : (a) == 0x7103869874ULL ? 0x7103869474ULL : \
    (a) == 0x7103828300ULL ? 0x7103827f00ULL : (a) == 0x710382b690ULL ? 0x710382b290ULL : (a) == 0x710382cb34ULL ? 0x710382c734ULL : \
    (a) == 0x710382d0a0ULL ? 0x710382cca0ULL : (a) == 0x710382d1ccULL ? 0x710382cdccULL : \
    (a) == 0x7103839a10ULL ? 0x7103839610ULL : (a) == 0x7103839b94ULL ? 0x7103839794ULL : (a) == 0x7103839de8ULL ? 0x71038399e8ULL : \
    (a) == 0x710366d1f0ULL ? 0x710366cdf0ULL : (a) == 0x710366d388ULL ? 0x710366cf88ULL : \
    (a) == 0x71036f2814ULL ? 0x71036f2414ULL : (a) == 0x710386fc30ULL ? 0x710386f830ULL : \
    (a) == 0x71035b5c50ULL ? 0x71035b5850ULL : (a) == 0x7102d099c0ULL ? 0x7102d099a0ULL :      /* ostringstream test; stringbuf::str (+0x20) */ \
    /* -0x250: the archive's inflate thread (start, and the next function = its end), the file-index lookup */ \
    (a) == 0x71035444c0ULL ? 0x7103544710ULL : (a) == 0x71035456d8ULL ? 0x7103545920ULL : (a) == 0x710353e330ULL ? 0x710353e580ULL : \
    /* +0x20: the fighter-module path formatter and its worker's call */ \
    (a) == 0x7101ea04d0ULL ? 0x7101ea04b0ULL : (a) == 0x71022b67d4ULL ? 0x71022b67b4ULL : \
    /* .data / .bss: +0x1000 in 13.0.2 */ \
    (a) == 0x71052c41b0ULL ? 0x71052c51b0ULL : (a) == 0x71052c4730ULL ? 0x71052c5730ULL : (a) == 0x71052c4738ULL ? 0x71052c5738ULL : \
    (a) == 0x71053097c0ULL ? 0x710530a7c0ULL : (a) == 0x7105309968ULL ? 0x710530a968ULL : (a) == 0x7105309985ULL ? 0x710530a985ULL : \
    (a) == 0x710593c3c0ULL ? 0x710593d3c0ULL : (a) == 0x710593a440ULL ? 0x710593b440ULL : (a) == 0x71052a32d8ULL ? 0x71052a42d8ULL : \
    (a) == 0x7107446040ULL ? 0x7107447040ULL : (a) == 0x71052c25b0ULL ? 0x71052c35b0ULL : (a) == 0x7105331f20ULL ? 0x7105332f20ULL : \
    (a) == 0x7104f16000ULL ? 0x7104f17000ULL : \
    /* the same in both: 0x7100047d20, 0x7100138534, 0x71000382a0, 0x7100653240, 0x7101788260, 0x7101519430, 0x710147f330,
     * 0x71017df5f0, 0x71017dfe50 (text below 0x71017e0000), 0x7104470aa8 (.rodata) */ \
    (a)))
#define SSBU_GAME_VERSION_NAME "13.0.2"
/* image layout (offsets from the load address; dynamic section and program headers of the 13.0.2 main.elf) */
#define GI_RO_END 0x4f17000ULL               /* start of the data segment */
#define GI_FILE_IMAGE 0x52a9570ULL           /* end of the data segment's file contents */
#define GI_INIT_ARRAY 0x52a8be0ULL           /* DT_INIT_ARRAY (DT_INIT_ARRAYSZ 0x990 in both) */
#define GI_DATA_PAGE_END 0x52a9000ULL        /* last whole page of the data segment's file contents */
#else
#define GA(a) ((uint64_t)(a))
#define SSBU_GAME_VERSION_NAME "13.0.4"
#define GI_RO_END 0x4f16000ULL
#define GI_FILE_IMAGE 0x52a8570ULL
#define GI_INIT_ARRAY 0x52a7be0ULL
#define GI_DATA_PAGE_END 0x52a8000ULL
#endif
/* the same in both builds: RELA 0x39c8070 / 0x7ad0d8, JMPREL 0x4175148 / 0xc600, .dynsym 0x4197610, .dynstr 0x41c11f0,
 * .rodata from 0x39c8000; the whole image (bss included) fits IMAGE_SIZE 0x7500000 (13.0.2 ends at 0x7448000) */

#endif
