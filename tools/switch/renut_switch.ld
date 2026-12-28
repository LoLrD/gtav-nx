/* pgr4-nx (2026-12-10): libnx's switch.ld (devkitPro libnx) with the render thread's hot functions pinned
   after crt0 (RENUT_PIN_HOT_CODE in app/CMakeLists.txt points the build's specs here). Written by
   tools/switch/pin_plan.py --write; everything else is switch.ld as it was. */
OUTPUT_ARCH(aarch64)
ENTRY(_start)

PHDRS
{
	code   PT_LOAD FLAGS(5) /* Read | Execute */;
	rodata PT_LOAD FLAGS(4) /* Read */;
	data   PT_LOAD FLAGS(6) /* Read | Write */;
	dyn    PT_DYNAMIC;
}

SECTIONS
{
	PROVIDE_HIDDEN( __start__ = 0x0 );

	/* =========== CODE section =========== */
	. = __start__;
	PROVIDE_HIDDEN( __code_start = . );

	.text :
	{
		KEEP (*(.crt0))
		/* pgr4-nx (2026-12-10, RENUT_PIN_HOT_CODE): the render thread's hot functions at fixed places in the
		   A57's L1 instruction cache (48 KB, three 16 KB ways, 64-byte lines), so that what the linker puts
		   elsewhere never moves them (docs/render-thread-emulation-plan.md, "The hot code pinned"). Each unit
		   (a function, or a pack of them at fixed offsets with room to grow) starts at ALIGN(16 KB) + its
		   phase. The
		   layout and phases: tools/switch/pin_plan.py. */
		. = ALIGN(0x4000) + 0x2080;  /* FastDrawLocked */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L14FastDrawLockedEPKhRKNS0_8DrawCallEPKNS0_15ReplayConstantsE* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L14FastDrawLockedEPKhRKNS0_8DrawCallEPKNS0_15ReplayConstantsE*)
		. = ALIGN(0x4000) + 0x1a80;  /* WholeGeometryTry */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L16WholeGeometryTry* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L16WholeGeometryTry*)
		. = ALIGN(0x4000) + 0x0340;  /* FillTextures */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L12FillTextures* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L12FillTextures*)
		. = ALIGN(0x4000) + 0x3880;  /* DeviceForDraw */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L13DeviceForDraw* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L13DeviceForDraw*)
		. = ALIGN(0x4000) + 0x07c0;  /* PushFloatConstantsGroups */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L24PushFloatConstantsGroups* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L24PushFloatConstantsGroups*)
		. = ALIGN(0x4000) + 0x3c40;  /* DrawStateLockedInner */
		*(.text._ZN5renut3gpu20DrawStateLockedInner* .text.hot._ZN5renut3gpu20DrawStateLockedInner*)
		. = ALIGN(0x4000) + 0x3280;  /* BindStreams */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L11BindStreams* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L11BindStreams*)
		. = ALIGN(0x4000) + 0x1800;  /* PrepareGeometry */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L15PrepareGeometry* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L15PrepareGeometry*)
		. = ALIGN(0x4000) + 0x0a00;  /* ResolveTargetsLockedImpl */
		*(.text._ZN5renut3gpuL24ResolveTargetsLockedImpl* .text.hot._ZN5renut3gpuL24ResolveTargetsLockedImpl*)
		. = ALIGN(0x4000) + 0x2a00;  /* GetHostSurfaceLocked */
		*(.text._ZN5renut3gpu20GetHostSurfaceLocked* .text.hot._ZN5renut3gpu20GetHostSurfaceLocked*)
		. = ALIGN(0x4000) + 0x2d00;  /* ConvertVertices */
		*(.text._ZN5renut3gpu15ConvertVertices* .text.hot._ZN5renut3gpu15ConvertVertices*)
		. = ALIGN(0x4000) + 0x0b00;  /* GetPipelineLocked */
		*(.text._ZN5renut3gpu17GetPipelineLocked* .text.hot._ZN5renut3gpu17GetPipelineLocked*)
		. = ALIGN(0x4000) + 0x1d00;  /* TilingLastTileBeforeReadLocked */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L30TilingLastTileBeforeReadLocked* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L30TilingLastTileBeforeReadLocked*)
		. = ALIGN(0x4000) + 0x39c0;  /* ResolveTarget */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L13ResolveTarget* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L13ResolveTarget*)
		. = ALIGN(0x4000) + 0x3c00;  /* ClearTargets */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L12ClearTargets* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L12ClearTargets*)
		. = ALIGN(0x4000) + 0x1340;  /* FillTexturesHot */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L15FillTexturesHot* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L15FillTexturesHot*)
		. = ALIGN(0x4000) + 0x0f00;  /* MakeKey */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L7MakeKey* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L7MakeKey*)
		. = ALIGN(0x4000) + 0x01c0;  /* BindTargets */
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L11BindTargets* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L11BindTargets*)
		. = ALIGN(0x4000) + 0x21c0;  /* BindTextureLocked */
		*(.text._ZN5renut3gpu17BindTextureLocked* .text.hot._ZN5renut3gpu17BindTextureLocked*)
		__renut_pin_pack19 = ALIGN(0x4000) + 0x1180;  /* the pack */
		. = __renut_pin_pack19 + 0x0;
		*(.text._ZN5renut3gpu13render_thread12_GLOBAL__N_1L12RunRingDrawsEPv* .text.hot._ZN5renut3gpu13render_thread12_GLOBAL__N_1L12RunRingDrawsEPv*)
		. = __renut_pin_pack19 + 0x480;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L14RunCaptureItemEPv* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L14RunCaptureItemEPv*)
		. = __renut_pin_pack19 + 0x1c00;
		*(.text._ZN5renut3gpu15DrawStateLockedEPKh* .text.hot._ZN5renut3gpu15DrawStateLockedEPKh*)
		. = __renut_pin_pack19 + 0x23c0;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L19PushSharedConstants* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L19PushSharedConstants*)
		. = __renut_pin_pack19 + 0x2ec0;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L14PagesCleanImpl* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L14PagesCleanImpl*)
		. = __renut_pin_pack19 + 0x40c0;
		*(.text._ZN5banjo9renut_gpu13ContentHash64* .text.hot._ZN5banjo9renut_gpu13ContentHash64*)
		. = __renut_pin_pack19 + 0x46c0;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L16BindWholeStreams* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L16BindWholeStreams*)
		. = __renut_pin_pack19 + 0x5640;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L14SpecInputsSame* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L14SpecInputsSame*)
		. = __renut_pin_pack19 + 0x6540;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L17SpecInputsCompare* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L17SpecInputsCompare*)
		. = __renut_pin_pack19 + 0x6e00;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L19RenderStateIdLocked* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L19RenderStateIdLocked*)
		. = __renut_pin_pack19 + 0x7a80;
		*(.text._ZN5renut3gpu16FindShaderLocked* .text.hot._ZN5renut3gpu16FindShaderLocked*)
		. = __renut_pin_pack19 + 0x7e40;
		*(.text._ZN5renut3gpu10FindRecordIN12_GLOBAL__N_113SurfaceRecordE* .text.hot._ZN5renut3gpu10FindRecordIN12_GLOBAL__N_113SurfaceRecordE*)
		. = __renut_pin_pack19 + 0x81c0;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L15ComputeViewport* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L15ComputeViewport*)
		. = __renut_pin_pack19 + 0x8c40;
		*(.text._ZN5renut3gpu20GetFramebufferLocked* .text.hot._ZN5renut3gpu20GetFramebufferLocked*)
		. = __renut_pin_pack19 + 0x9a80;
		*(.text._ZN5renut3gpu11UnuseTarget* .text.hot._ZN5renut3gpu11UnuseTarget*)
		. = __renut_pin_pack19 + 0xa540;
		*(.text._ZN5renut3gpu9UseTarget* .text.hot._ZN5renut3gpu9UseTarget*)
		. = __renut_pin_pack19 + 0xacc0;
		*(.text._ZN5renut3gpu6detail28CompleteLevelReadbacksLocked* .text.hot._ZN5renut3gpu6detail28CompleteLevelReadbacksLocked*)
		. = __renut_pin_pack19 + 0xb640;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L12BindingWords* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L12BindingWords*)
		. = __renut_pin_pack19 + 0xcf40;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L18GatherTargetsWords* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L18GatherTargetsWords*)
		. = __renut_pin_pack19 + 0xdf80;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L19ComputeViewportSlow* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L19ComputeViewportSlow*)
		. = __renut_pin_pack19 + 0xef40;
		*(.text._ZN5renut3gpu14SetTilesLocked* .text.hot._ZN5renut3gpu14SetTilesLocked*)
		. = __renut_pin_pack19 + 0xfa40;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L16SetDrawDepthBias* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L16SetDrawDepthBias*)
		. = __renut_pin_pack19 + 0xfe40;
		*(.text._ZN5renut3gpu13render_thread12_GLOBAL__N_1L3RunEv* .text.hot._ZN5renut3gpu13render_thread12_GLOBAL__N_1L3RunEv*)
		. = __renut_pin_pack19 + 0x117c0;
		*(.text._ZN5renut3gpu12_GLOBAL__N_1L18PushFloatConstantsEPN5plume* .text.hot._ZN5renut3gpu12_GLOBAL__N_1L18PushFloatConstantsEPN5plume*)
		. = __renut_pin_pack19 + 0x131c0;
		. = ALIGN(64);
		*(.text.unlikely .text.*_unlikely .text.unlikely.*)
		*(.text.exit .text.exit.*)
		*(.text.startup .text.startup.*)
		*(.text.hot .text.hot.*)
		*(.text .stub .text.* .gnu.linkonce.t.*)
		. = ALIGN(8);
	} :code

	.init :
	{
		KEEP( *(.init) )
		. = ALIGN(8);
	} :code

	.plt :
	{
		*(.plt)
		*(.iplt)
		. = ALIGN(8);
	} :code

	.fini :
	{
		KEEP( *(.fini) )
		. = ALIGN(8);
	} :code

	/* =========== RODATA section =========== */
	. = ALIGN(0x1000);
	PROVIDE_HIDDEN( __rodata_start = . );

	.nx-module-name : { KEEP (*(.nx-module-name)) } :rodata

	.rela.dyn : { *(.rela.*) } :rodata
	.relr.dyn : { *(.relr.*) } :rodata

	.hash     : { *(.hash) } :rodata
	.gnu.hash : { *(.gnu.hash) } :rodata

	.dynsym   : { *(.dynsym) } :rodata
	.dynstr   : { *(.dynstr) } :rodata

	.rodata :
	{
		*(.rodata .rodata.* .gnu.linkonce.r.*)
		. = ALIGN(8);
	} :rodata

	.tls.align :
	{
		QUAD( MAX( ALIGNOF(.tdata), ALIGNOF(.tbss) ) )
	} :rodata

	PROVIDE_HIDDEN( __tls_align = ADDR(.tls.align) );

	.gcc_except_table  : { *(.gcc_except_table .gcc_except_table.*) } :rodata
	.eh_frame_hdr      : { *(.eh_frame_hdr) *(.eh_frame_entry .eh_frame_entry.*) } :rodata
	.eh_frame          : { KEEP (*(.eh_frame)) *(.eh_frame.*) } :rodata
	.gnu_extab         : { *(.gnu_extab*) } : rodata
	.exception_ranges  : { *(.exception_ranges .exception_ranges*) } :rodata

	PROVIDE_HIDDEN( __eh_frame_hdr_start = ADDR(.eh_frame_hdr)                         );
	PROVIDE_HIDDEN( __eh_frame_hdr_end   = ADDR(.eh_frame_hdr) + SIZEOF(.eh_frame_hdr) );

	.gnu.version       : { *(.gnu.version) } :rodata
	.gnu.version_d     : { *(.gnu.version_d) } :rodata
	.gnu.version_r     : { *(.gnu.version_r) } :rodata

	.note.gnu.build-id : { *(.note.gnu.build-id) } :rodata

	/* =========== RELRO section =========== */
	. = ALIGN(0x1000);
	PROVIDE_HIDDEN( __relro_start = . );

	.preinit_array :
	{
		PROVIDE_HIDDEN( __preinit_array_start = . );
		KEEP (*(.preinit_array))
		PROVIDE_HIDDEN( __preinit_array_end = . );
	} :data

	.init_array :
	{
		PROVIDE_HIDDEN( __init_array_start = . );
		KEEP( *(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)) )
		KEEP( *(.init_array .ctors) )
		PROVIDE_HIDDEN( __init_array_end = . );
	} :data

	.fini_array :
	{
		PROVIDE_HIDDEN( __fini_array_start = . );
		KEEP( *(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)) )
		KEEP( *(.fini_array .dtors) )
		PROVIDE_HIDDEN( __fini_array_end = . );
	} :data

	.data.rel.ro :
	{
		*(.data.rel.ro.local* .gnu.linkonce.d.rel.ro.local.*)
		*(.data.rel.ro .data.rel.ro.* .gnu.linkonce.d.rel.ro.*)
		. = ALIGN(8);
	} :data

	.dynamic : { *(.dynamic) } :data :dyn

	.got     : { *(.got) *(.igot) } :data
	.got.plt : { *(.got.plt)  *(.igot.plt) } :data

	PROVIDE_HIDDEN( __got_start__ = ADDR(.got)                        );
	PROVIDE_HIDDEN( __got_end__   = ADDR(.got.plt) + SIZEOF(.got.plt) );

	/* =========== DATA section =========== */
	. = ALIGN(0x1000);
	PROVIDE_HIDDEN( __data_start = . );

	.data :
	{
		*(.data .data.* .gnu.linkonce.d.*)
		SORT(CONSTRUCTORS)
		. = ALIGN(8);
	} :data

	.tdata :
	{
		*(.tdata .tdata.* .gnu.linkonce.td.*)
		. = ALIGN(8);
	} :data

	PROVIDE_HIDDEN( __tdata_lma     = ADDR(.tdata)                  );
	PROVIDE_HIDDEN( __tdata_lma_end = ADDR(.tdata) + SIZEOF(.tdata) );

	.tbss :
	{
		*(.tbss .tbss.* .gnu.linkonce.tb.*)
		*(.tcommon)
		. = ALIGN(8);
	} :data

	.bss :
	{
		*(.dynbss)
		*(.bss .bss.* .gnu.linkonce.b.*)
		*(COMMON)
		. = ALIGN(8);
	} :data

	/* Reserve space for the TLS segment of the main thread */
	.main.tls ALIGN(MAX(ALIGNOF(.tdata),ALIGNOF(.tbss))) :
	{
		. += SIZEOF(.tdata);
		. = ALIGN(ALIGNOF(.tbss));
		. += SIZEOF(.tbss);
	} :data

	PROVIDE_HIDDEN( __tls_start   = ADDR(.main.tls)                     );
	PROVIDE_HIDDEN( __tls_end     = ADDR(.main.tls) + SIZEOF(.main.tls) );

	PROVIDE_HIDDEN( __bss_start__ = ADDR(.bss) );
	PROVIDE_HIDDEN( __bss_end__   = __tls_end  );

	PROVIDE_HIDDEN( __end__ = . );

	/* =========== Argument buffer =========== */
	. = ALIGN(0x1000);
	PROVIDE_HIDDEN( __argdata__ = . );

	/* ==================
	   ==== Metadata ====
	   ================== */

	/* Discard sections that difficult post-processing */
	/DISCARD/ : { *(.group .comment .note) }

	/* Stabs debugging sections. */
	.stab          0 : { *(.stab) }
	.stabstr       0 : { *(.stabstr) }
	.stab.excl     0 : { *(.stab.excl) }
	.stab.exclstr  0 : { *(.stab.exclstr) }
	.stab.index    0 : { *(.stab.index) }
	.stab.indexstr 0 : { *(.stab.indexstr) }

	/* DWARF debug sections.
	   Symbols in the DWARF debugging sections are relative to the beginning
	   of the section so we begin them at 0. */

	/* DWARF 1 */
	.debug          0 : { *(.debug) }
	.line           0 : { *(.line) }

	/* GNU DWARF 1 extensions */
	.debug_srcinfo  0 : { *(.debug_srcinfo) }
	.debug_sfnames  0 : { *(.debug_sfnames) }

	/* DWARF 1.1 and DWARF 2 */
	.debug_aranges  0 : { *(.debug_aranges) }
	.debug_pubnames 0 : { *(.debug_pubnames) }

	/* DWARF 2 */
	.debug_info     0 : { *(.debug_info) }
	.debug_abbrev   0 : { *(.debug_abbrev) }
	.debug_line     0 : { *(.debug_line) }
	.debug_frame    0 : { *(.debug_frame) }
	.debug_str      0 : { *(.debug_str) }
	.debug_loc      0 : { *(.debug_loc) }
	.debug_macinfo  0 : { *(.debug_macinfo) }
}
