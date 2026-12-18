/* Input: references/UniXNU-Adreno830/A830Votes.cpp */
/* SPDX-License-Identifier: MIT */
/* Input: references/UniXNU-Adreno830/A830Votes.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_VOTES_H
#define A830_VOTES_H
#include <IOKit/IOTypes.h>
#include <stdint.h>
/* Input: references/UniXNU-Adreno830/A830Regs.h */
/* SPDX-License-Identifier: MIT */
/*
 * A830Regs.h：A830（Gen8，chip id 0x44050001，DT "qcom,adreno-gpu-gen8-0-1"）/ SM8750 / 一加 13T PKX110
 * 的唯一寄存器头文件。驱动的每个模块（A830Smmu、A830Gmu、A830Hfi、A830Votes、A830Cp、A830Zap、A830Irq、
 * A830Fence、A830Dcvs、Adreno830Start、参数化后的 NativeAdreno* 与主机测试）都从这里取硬件事实。
 *
 * 由下列输入合并、去重、统一命名而来（docs/ARCHITECTURE.md 0.4、2.2；IMPLEMENTATION_PLAN M0）：
 *   docs/inputs/power-gmu/A830PowerGmuRegs.h  电源、时钟、GMU、HFI、RSCC、CX_MISC、RPMh 编码、超时
 *   docs/inputs/perf/a830_perf_regs.h         中断、忙计数、LLCC、DPU、面板
 *   docs/inputs/regs/a8xx_regs.txt、a8xx_gmu_regs.txt（Mesa 寄存器 XML 导出）与 ARCHITECTURE 第 4 节用到的
 *   CP/RBBM/UCHE/GBIF/SMMU/GMU 偏移和取值。
 * 只放硬件事实（地址、偏移、位、取值、编码、超时上限），不含流程代码；流程见 ARCHITECTURE 第 4 节。
 *
 * 来源标注（每组注释里写明）：
 *   [MESA] freedreno 寄存器 XML（MIT）：a6xx.xml、a6xx_gmu.xml、adreno_pm4.xml 的 A8XX 变体
 *   [KGSL] 本机型 KGSL gen8：gen8_reg.h、adreno_gen8*.c、adreno_hfi.h、kgsl_gmu_core.h、adreno-gpulist.h（gen8_0_1）
 *   [LNX]  Linux drm/msm a8xx_gpu.c、a6xx_gmu.c、a6xx_gpu.c、a8xx_catalog.c；iommu/arm-smmu.h；soc/qcom/llcc-qcom.c；dpu1
 *   [CLK]  Linux clk/qcom gpucc-sm8750.c、gcc-sm8750.c、gxclkctl-kaanapali.c
 *   [DT]   本机运行时设备树（live.dts）
 *   [HW]   本机实测（PKX110）；[SOC] 同 SoC 实测（annibale、hummer）
 *   [ARCH] docs/ARCHITECTURE.md 的取值（括号内为节号）；两个来源冲突时注释写明取哪个、为什么
 *   GPL 源码（KGSL、Linux）只用来核对事实，这里的名字、组织和注释都是自写的。
 *
 * 命名与约定：
 *   A8XX_<名>         GPU 地址空间的 dword 偏移（物理地址 = 0x03D00000 + 4×dword，ARCH 0.3）。GPU 块用 Mesa A8XX
 *                     的名字；GMU 块用 KGSL gen8 的 GMUCX_/GMUAO_ 写法（Mesa 的 GMU 名字按代际混用，A8XX 版本不全）；
 *                     CX_MISC 用 KGSL 的 GPU 空间偏移（0x27800 起）。名字带 _PIPE 的寄存器按管线分组，访问前先写
 *                     A8XX_CP_APERTURE_CNTL_HOST 选管线（ARCH 4.8），用完写回 0。
 *   reg64             <名> 是低 32 位，<名>_HI 是高 32 位（低地址 +1）；SMMU 的 64 位寄存器同理（字节 +4）。
 *   A8XX_RSCC_*       GPU RSCC 块内 dword 偏移（相对 0x03D50000）。
 *   A830_SMMU_*       GPU SMMU（MMU-500，0x03DA0000）块内字节偏移、位与取值。
 *   SM8750_GCC_*、SM8750_GPUCC_*  时钟控制器块内字节偏移。
 *   A830_*            本机/本驱动专有的取值、地址布局、编码、超时；SM8750_* 为 SoC 级窗口与非 GPU 块。
 *   位字段宏           <寄存器宏名>_<字段名>；取值宏 A830_<寄存器>_VALUE 或按用途命名。
 * 电源域：A8XX_RBBM_*、A8XX_CP_*、A8XX_UCHE_*、GRAS/RB/SP/TPL1 属 GX，只能在 OOB_GPU 应答且
 *   GMUCX_GFX_PWR_CLK_STATUS[1:0]==0 之后访问（ARCH 4.7.8），否则同步外部中止；GBIF（0x3C00 起）、GMU、RSCC、
 *   CX_MISC 属 CX，S1 第 9 步之后可访问（ARCH 4.2.2）。
 * 访问宽度：全部 32 位，唯一例外是 SMMU 的 TLBIVA/TLBIVAA/TLBIVAL/TLBIVAAL，必须单条 64 位存储（ARCH 4.5.2）。
 * 只记录、不作判据（ARCH 第 10 节）：sGFSR、CB FSR、CP_RB_RPTR/WPTR 初值、CP_SQE_CNTL 读回、GMU AO bit3/bit5、
 *   GMU2HOST bit23、GPU_CX_BUSY_STATUS、CX_MISC_GFX_PWR_CLK_STATUS、SW_FUSE_VALUE；这些宏的注释里标“只记录”。
 *
 * 不在这里的东西：非上下文表、保护表、GBIF CX 表、AO HWCG 表、双三次权重、pwrup/ifpc/dyn 表在生成的 A830HwInit.h；
 *   各 bin 档位表、DDR/CNOC/GMU 档表在 platform/sm8750/Sm8750GpuLevels.h（生成，经 Adreno830Board 传入）；
 *   SMC 功能号在 platform/sm8750/Sm8750Scm.h（SM8750_SCM_*）；apps DRV-2 的 TCS 布局在 platform/sm8750/Sm8750Rpmh.h。
 *
 * 本文件可独立用 C11 与 C++17（及内核的 gnu17、gnu++2b）编译，只依赖 <stdint.h>，不定义任何对象或函数。
 */
#ifndef A830_REGS_H
#define A830_REGS_H
#include <stdint.h>

#if defined(__cplusplus)
#define A830_STATIC_ASSERT(expr, why) static_assert((expr), why)
#else
#define A830_STATIC_ASSERT(expr, why) _Static_assert((expr), why)
#endif

/* ===================================================================================================================
 * 1. 物理窗口与地址换算 [DT][ARCH 0.3、3.2]
 *    运行期一律用 Adreno830Board 传入的窗口；这里的值是生成器与主机测试比对用的期望值，也是换算宏的基准。
 * =================================================================================================================== */
#define A830_GPU_PHYS                   0x03D00000ull  /* kgsl_3d0_reg_memory：GX 寄存器与 CX 侧 GBIF */
#define A830_GPU_BYTES                  0x00040000u
#define A830_GMU_PHYS                   0x03D37000ull  /* gmu@3d37000 "gmu"：GMU CX、GMU AO（经 dword 偏移换算） */
#define A830_GMU_BYTES                  0x00068000u
#define A830_GMU_AO_PHYS                0x03D40000ull  /* "gmu_ao_blk_dec0"（KGSL 单独映射；本驱动经 gmu 窗口访问 GMUAO） */
#define A830_GMU_AO_BYTES               0x00010000u
#define A830_RSCC_PHYS                  0x03D50000ull  /* GPU 节点 "rscc" */
#define A830_RSCC_BYTES                 0x00010000u
#define A830_CX_DBGC_PHYS               0x03D61000ull  /* "cx_dbgc" */
#define A830_CX_DBGC_BYTES              0x00003000u
#define A830_GX_GDSCR_PHYS              0x03D68024ull  /* gx_clkctl_gx_gdsc 的 GDSCR [DT][CLK] */
#define A830_GX_CFG_GDSCR_PHYS          0x03D68028ull  /* CFG_GDSCR = GDSCR + 4 */
#define A830_GPUCC_PHYS                 0x03D90000ull  /* clock-controller@3d90000 */
#define A830_GPUCC_BYTES                0x00009800u
#define A830_CX_MISC_PHYS               0x03D9E000ull  /* GPU 节点 "cx_misc" */
#define A830_CX_MISC_BYTES              0x00002000u
#define A830_SMMU_PHYS                  0x03DA0000ull  /* kgsl-smmu@3da0000 */
#define A830_SMMU_BYTES                 0x00040000u
#define A830_ZAP_PHYS                   0x9B09A000ull  /* gpu-microcode@9b09a000，no-map */
#define A830_ZAP_BYTES                  0x00002000u
#define SM8750_GCC_PHYS                 0x00100000ull
#define SM8750_GCC_BYTES                0x001F4200u
#define SM8750_RSC_DRV2_PHYS            0x16520000ull  /* apps_rsc "drv-2"：tcs-offset 0xD00、tcs-distance 0x2A0 [DT][HW] */
#define SM8750_RSC_DRV2_BYTES           0x00010000u
#define SM8750_CMD_DB_PHYS              0x81C60000ull  /* aop_cmd_db_region */
#define SM8750_CMD_DB_BYTES             0x00020000u
#define SM8750_SMEM_PHYS                0x81D00000ull  /* 只允许读 [0x1000,0x9E000) 与 [0x1FF000,0x200000) [HW] */
#define SM8750_SMEM_BYTES               0x00200000u
#define SM8750_QFPROM_PHYS              0x221C8000ull  /* qfprom 中含 GPU 速度档的页 */
#define SM8750_QFPROM_BYTES             0x00001000u
#define SM8750_QFPROM_GPU_SPEED_BIN     0x00000138u    /* gpu_speed_bin@138：reg <0x138 2>，bits [8:0] */
#define SM8750_GPU_SPEED_BIN_MASK       0x000001FFu
#define SM8750_AOSS_QMP_PHYS            0x0C300000ull  /* aoss_qmp 消息区 */
#define SM8750_AOSS_QMP_BYTES           0x00000400u
#define SM8750_IPCC_PHYS                0x00406000ull  /* ipcc_mproc */
#define SM8750_IPCC_BYTES               0x00001000u
#define SM8750_TSENS2_TM_PHYS           0x0C22A000ull  /* tsens2 第一段（TM） */
#define SM8750_TSENS2_TM_BYTES          0x000001FFu

/* GPU 空间 dword 偏移的换算。GMU 与 CX_MISC 的寄存器沿用 KGSL 的 GPU 空间偏移，经各自窗口访问。 */
#define A830_GPU_REG_BYTE(dw)           (4u * (uint32_t)(dw))                              /* GPU 窗口内字节偏移 */
#define A830_GPU_REG_PHYS(dw)           (A830_GPU_PHYS + 4ull * (uint64_t)(dw))            /* 物理地址 */
#define A830_GMU_WIN_DELTA              0x00037000u    /* A830_GMU_PHYS - A830_GPU_PHYS */
#define A830_GMU_REG_BYTE(dw)           (4u * (uint32_t)(dw) - A830_GMU_WIN_DELTA)         /* gmu 窗口内字节偏移 */
#define A830_CX_MISC_WIN_DELTA          0x0009E000u    /* A830_CX_MISC_PHYS - A830_GPU_PHYS */
#define A830_CX_MISC_REG_BYTE(dw)       (4u * (uint32_t)(dw) - A830_CX_MISC_WIN_DELTA)     /* cx_misc 窗口内字节偏移 */
#define A830_RSCC_REG_BYTE(dw)          (4u * (uint32_t)(dw))                              /* rscc 窗口内字节偏移 */
#define A830_RSCC_REG_PHYS(dw)          (A830_RSCC_PHYS + 4ull * (uint64_t)(dw))
#define A830_GPU_REG_IN_WINDOW(dw)      ((uint32_t)(dw) < A830_GPU_BYTES / 4u)
#define A830_GMU_REG_IN_WINDOW(dw)      ((uint32_t)(dw) >= A830_GMU_WIN_DELTA / 4u && \
                                         (uint32_t)(dw) < (A830_GMU_WIN_DELTA + A830_GMU_BYTES) / 4u)
#define A830_CX_MISC_REG_IN_WINDOW(dw)  ((uint32_t)(dw) >= A830_CX_MISC_WIN_DELTA / 4u && \
                                         (uint32_t)(dw) < (A830_CX_MISC_WIN_DELTA + A830_CX_MISC_BYTES) / 4u)

/* ===================================================================================================================
 * 2. RBBM [MESA][KGSL gen8_reg.h]（GX 域）
 * =================================================================================================================== */
#define A8XX_RBBM_GBIF_HALT             0x0000Au       /* GX 侧 GBIF 停机；bit0 = 停 GX 客户端 */
#define A8XX_RBBM_GBIF_HALT_ACK         0x0000Bu
#define A8XX_RBBM_STATUS                0x00012u
#define A8XX_RBBM_STATUS1               0x00013u       /* 超时转储 */
#define A8XX_RBBM_GFX_STATUS            0x00015u       /* 超时转储 */
#define A8XX_RBBM_INTERFACE_HANG_INT_CNTL 0x0002Fu
#define A8XX_RBBM_INT_CLEAR_CMD         0x00061u       /* 写 1 清 */
#define A8XX_RBBM_INT_0_MASK            0x00062u
#define A8XX_RBBM_INT_0_STATUS          0x0006Au       /* 屏蔽后的状态；未屏蔽影子见 A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW */
#define A8XX_RBBM_SW_FUSE_INT_STATUS    0x00071u
#define A8XX_RBBM_SW_FUSE_INT_MASK      0x00072u
#define A8XX_RBBM_CLOCK_CNTL_GLOBAL     0x0009Au
#define A8XX_RBBM_CGC_GLOBAL_LOAD_CMD   0x0009Bu
#define A8XX_RBBM_CGC_P2S_TRIG_CMD      0x0009Cu
#define A8XX_RBBM_CGC_P2S_STATUS        0x0009Fu
#define A8XX_RBBM_CGC_0_PC              0x0010Bu
#define A8XX_RBBM_PERFCTR_GPU_BUSY_MASKED 0x0019Eu
#define A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS 0x0019Fu    /* A7XX 是 0x50F */
#define A8XX_RBBM_PERFCTR_CP(i)         (0x001B0u + 2u * (uint32_t)(i))   /* reg64 数组，14 个；CP0 由 CP_PERFCTR_CP_SEL[0]=1 计周期 */
#define A8XX_RBBM_PERFCTR_CP_COUNT      14u
#define A8XX_RBBM_PERFCTR_SRAM_INIT_CMD 0x00449u       /* A7XX 是 0x50E */
#define A8XX_RBBM_PERFCTR_CNTL          0x00460u
#define A8XX_RBBM_SLICE_PERFCTR_CNTL    0x00500u
#define A8XX_RBBM_SLICE_INTERFACE_HANG_INT_CNTL 0x0058Fu
#define A8XX_RBBM_SLICE_PERFCTR_SRAM_INIT_CMD 0x005E8u
#define A8XX_RBBM_SECVID_TRUST_CNTL     0x0F400u       /* 决不直接写：ZAP 可用时受安全保护，写即 XPU 违规（ARCH 4.11） */
#define A8XX_RBBM_SECVID_TSB_TRUSTED_BASE 0x0F800u     /* reg64 */
#define A8XX_RBBM_SECVID_TSB_TRUSTED_BASE_HI 0x0F801u
#define A8XX_RBBM_SECVID_TSB_TRUSTED_SIZE 0x0F802u
#define A8XX_RBBM_SECVID_TSB_CNTL       0x0F803u

/* RBBM_INT_0_STATUS / _MASK / INT_CLEAR_CMD 的位 [MESA A6XX_RBBM_INT_0_MASK][KGSL GEN8_INT_*] */
#define A8XX_RBBM_INT_0_GPU_IDLE        (1u << 0)
#define A8XX_RBBM_INT_0_CP_AHB_ERROR    (1u << 1)
#define A8XX_RBBM_INT_0_ATB_ASYNCFIFO_OVERFLOW (1u << 6)
#define A8XX_RBBM_INT_0_GPC_ERROR       (1u << 7)
#define A8XX_RBBM_INT_0_CP_SW           (1u << 8)
#define A8XX_RBBM_INT_0_CP_HW_ERROR     (1u << 9)
#define A8XX_RBBM_INT_0_PM4CPINTERRUPT  (1u << 15)     /* 正常事件，只计数 */
#define A8XX_RBBM_INT_0_CP_RB_DONE_TS   (1u << 17)     /* 正常事件，只计数 */
#define A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS (1u << 20)   /* 环栅栏 CP_EVENT_WRITE7(CACHE_CLEAN|IRQ) 完成 */
#define A8XX_RBBM_INT_0_ATB_BUS_OVERFLOW (1u << 22)
#define A8XX_RBBM_INT_0_HANG_DETECT     (1u << 23)
#define A8XX_RBBM_INT_0_UCHE_OOB_ACCESS (1u << 24)
#define A8XX_RBBM_INT_0_UCHE_TRAP       (1u << 25)
#define A8XX_RBBM_INT_0_TSB_WRITE_ERROR (1u << 28)
#define A8XX_RBBM_INT_0_SW_FUSE_VIOLATION (1u << 29)
/* A8XX_INT_MASK = Linux A8XX_INT_MASK = KGSL GEN8_INT_MASK（ARCH 4.8 第 16 步）：位 1,6,7,8,9,15,17,20,22,23,24,25,28,29 */
#define A8XX_INT_MASK                   0x33D283C2u
/* 错误位：INT_MASK 去掉 bit15、bit17 两个正常事件与 bit20 栅栏（ARCH 4.12.3 第 4 步，含 bit8 CP_SW；
 * docs/inputs/perf 的 A8XX_INT_ERRORS 漏了 bit8，以 ARCH 为准） */
#define A8XX_INT_ERRORS                 0x33C003C2u
#define A8XX_INT_FATAL                  (A8XX_RBBM_INT_0_CP_HW_ERROR | A8XX_RBBM_INT_0_HANG_DETECT)  /* 上半部立即降掩码 */
#define A830_INT_MASK_FENCE_ONLY        A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS   /* 致命错误后只留栅栏中断：0x00100000 */

/* RBBM_STATUS [MESA A8XX]：空闲判据 = 除 bit0 外全 0，且 RBBM_INT_0_STATUS 的 HANG_DETECT 为 0（ARCH 4.9） */
#define A8XX_RBBM_STATUS_CP_AHB_BUSY_CX_MASTER (1u << 0)
#define A8XX_RBBM_STATUS_CP_BUSY        (1u << 2)
#define A8XX_RBBM_STATUS_GPU_BUSY_IGN_AHB (1u << 23)
#define A8XX_RBBM_STATUS_BUSY_MASK      (~A8XX_RBBM_STATUS_CP_AHB_BUSY_CX_MASTER)
#define A8XX_RBBM_CGC_P2S_STATUS_TXDONE (1u << 0)      /* 轮询上限 10 µs，超时只记录（ARCH 4.11 第 11 步） */
#define A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS_DONE (1u << 0)
#define A8XX_RBBM_GBIF_HALT_GX          (1u << 0)

/* hw_init 取值（ARCH 4.8）[LNX a8xx hw_init][KGSL gen8_start] */
#define A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN (1u << 30)
#define A830_HANG_DETECT_CYCLES         0x00CFFFFFu    /* KGSL gen8_0_1 hang_detect_cycles */
#define A830_RBBM_INTERFACE_HANG_INT_CNTL_VALUE 0x40CFFFFFu
#define A830_RBBM_SLICE_INTERFACE_HANG_INT_CNTL_VALUE 0x40000000u
#define A830_RBBM_PERFCTR_GPU_BUSY_MASKED_VALUE 0xFFFFFFFFu
#define A830_RBBM_PERFCTR_CNTL_VALUE    0x00000001u    /* RBBM_PERFCTR_CNTL 与 RBBM_SLICE_PERFCTR_CNTL 都写 1 */
/* HWCG（ARCH 4.11 第 11 步） */
#define A830_RBBM_CGC_0_PC_VALUE        0x00000702u

/* ===================================================================================================================
 * 3. CP [MESA][KGSL gen8_reg.h]（GX 域）
 *    注意：Gen8 的 CP_SQE_CNTL 是 0x815，0x808 在 Gen8 上是 CP_RB_RPTR_ADDR_BV（A7XX 的 0x808 才是 SQE_CNTL），决不能写 0x808
 *    当作启动 SQE（ARCH 2.2、4.9）。
 * =================================================================================================================== */
#define A8XX_CP_RB_BASE                 0x00800u       /* reg64 */
#define A8XX_CP_RB_BASE_HI              0x00801u
#define A8XX_CP_RB_CNTL                 0x00802u
#define A8XX_CP_RB_RPTR_WR              0x00803u
#define A8XX_CP_RB_RPTR_ADDR            0x00804u       /* reg64：BR 的 RPTR 影子 = memptrs+0 */
#define A8XX_CP_RB_RPTR_ADDR_HI         0x00805u
#define A8XX_CP_RB_RPTR                 0x00806u       /* 启动前读到的值只记录 */
#define A8XX_CP_RB_WPTR                 0x00807u       /* 只用围栏写（ARCH 4.13.2） */
#define A8XX_CP_RB_RPTR_ADDR_BV         0x00808u       /* reg64：BV 的 RPTR 影子 = memptrs+8 */
#define A8XX_CP_RB_RPTR_ADDR_BV_HI      0x00809u
#define A8XX_CP_RB_RPTR_BV              0x0080Au
#define A8XX_CP_SMMU_STREAM_ID_LPAC     0x00814u       /* 非上下文表第一项，写 0x101：LPAC 用 SID1 取微码（ARCH 4.5.5） */
#define A8XX_CP_SQE_CNTL                0x00815u       /* 写 1 启动 SQE；读回只记录 */
#define A8XX_CP_SQE_INSTR_BASE          0x00816u       /* reg64 */
#define A8XX_CP_SQE_INSTR_BASE_HI       0x00817u
#define A8XX_CP_AQE_INSTR_BASE_0        0x00818u       /* reg64 */
#define A8XX_CP_AQE_INSTR_BASE_0_HI     0x00819u
#define A8XX_CP_AQE_INSTR_BASE_1        0x0081Au       /* reg64：只在开 LPAC 时写，首版不写 */
#define A8XX_CP_AQE_INSTR_BASE_1_HI     0x0081Bu
#define A8XX_CP_APERTURE_CNTL_HOST      0x0081Cu       /* 主机访问 _PIPE 寄存器前选管线；中断上半部从不碰 */
#define A8XX_CP_APERTURE_CNTL_GMU       0x0081Du
#define A8XX_CP_APERTURE_CNTL_CD        0x0081Eu
#define A8XX_CP_CP2GMU_STATUS           0x00822u       /* 超时转储；bit0 IFPC */
#define A8XX_CP_SCRATCH_GLOBAL(i)       (0x0082Au + (uint32_t)(i))        /* 4 个；[2] = 0x82C 存栅栏序号（A7XX 是 0x885） */
#define A8XX_CP_SCRATCH_GLOBAL_COUNT    4u
#define A8XX_CP_SCRATCH_PIPE(i)         (0x00830u + (uint32_t)(i))        /* 5 个，按管线 */
#define A8XX_CP_SCRATCH_PIPE_COUNT      5u
#define A8XX_CP_RL_ERROR_DETAILS_0      0x00840u       /* 超时转储 */
#define A8XX_CP_RL_ERROR_DETAILS_1      0x00841u
#define A8XX_CP_APRIV_CNTL_PIPE         0x0084Du
#define A8XX_CP_PROTECT_CNTL_PIPE       0x0084Eu       /* BR、BV 各写一次 */
#define A8XX_CP_PROTECT_STATUS_PIPE     0x0084Fu
#define A8XX_CP_PROTECT_GLOBAL(i)       (0x00850u + (uint32_t)(i))        /* 64 个；表来自 A830HwInit.h */
#define A8XX_CP_PROTECT_GLOBAL_COUNT    64u
#define A8XX_CP_PROTECT_PIPE(i)         (0x008A0u + (uint32_t)(i))        /* 16 个；只写 [15]（last span，BR、BV） */
#define A8XX_CP_PROTECT_PIPE_COUNT      16u
#define A8XX_CP_HW_FAULT_STATUS_PIPE    0x008B3u
#define A8XX_CP_HW_FAULT_STATUS_MASK_PIPE 0x008B4u
#define A8XX_CP_INTERRUPT_STATUS_GLOBAL 0x008B5u
#define A8XX_CP_INTERRUPT_STATUS_MASK_GLOBAL 0x008B6u
#define A8XX_CP_INTERRUPT_STATUS_PIPE   0x008B7u
#define A8XX_CP_INTERRUPT_STATUS_MASK_PIPE 0x008B8u
#define A8XX_CP_PIPE_STATUS_PIPE        0x008B9u
#define A8XX_CP_SQE_STATUS_PIPE         0x008BBu
#define A8XX_CP_PERFCTR_CP_SEL(i)       (0x008D0u + (uint32_t)(i))        /* 21 个 */
#define A8XX_CP_PERFCTR_CP_SEL_COUNT    21u
#define A8XX_CP_ALWAYS_ON_COUNTER       0x008E7u       /* reg64；S8 与 GMU AO 计数器比对（ARCH 1.3 第 5 条） */
#define A8XX_CP_ALWAYS_ON_COUNTER_HI    0x008E8u
#define A8XX_CP_SQE_STAT_ADDR_PIPE      0x008F0u       /* 超时转储 0–15 号 */
#define A8XX_CP_SQE_STAT_DATA_PIPE      0x008F1u
#define A8XX_CP_IB1_BASE                0x00900u       /* reg64，按管线（KGSL 名 CP_IB1_BASE_LO_PIPE）；看门狗读 BR */
#define A8XX_CP_IB1_BASE_HI             0x00901u
#define A8XX_CP_IB1_REM_SIZE            0x00902u
#define A8XX_CP_IB2_BASE                0x00904u       /* reg64，按管线 */
#define A8XX_CP_IB2_BASE_HI             0x00905u
#define A8XX_CP_IB2_REM_SIZE            0x00906u

/* CP_RB_CNTL [MESA AXXX_CP_RB_CNTL]：BUFSZ = log2(环字节/8)，BLKSZ = log2(块字节/8) */
#define A8XX_CP_RB_CNTL_BUFSZ(log2_qw)  ((uint32_t)(log2_qw) & 0x3Fu)
#define A8XX_CP_RB_CNTL_BLKSZ(log2_qw)  (((uint32_t)(log2_qw) & 0x3Fu) << 8)
#define A8XX_CP_RB_CNTL_NO_UPDATE       (1u << 27)     /* 不写 RPTR 影子；本驱动不用 */
#define A830_RING_BYTES                 0x00008000u    /* 32 KiB = 8192 dword */
#define A830_RING_DWORDS                (A830_RING_BYTES / 4u)
#define A830_RING_BLOCK_BYTES           32u
#define A830_CP_RB_CNTL_VALUE           0x0000020Cu    /* BUFSZ 12、BLKSZ 2（ARCH 4.9；KGSL GEN8_CP_RB_CNTL_DEFAULT） */
#define A830_CP_SQE_CNTL_START          0x00000001u

/* CP_APERTURE_CNTL_HOST [MESA a8xx_aperture_cntl]：PIPEID [15:12]、SLICEID [18:16]、USESLICEID bit23 */
#define A8XX_CP_APERTURE_CNTL_HOST_PIPE(p) (((uint32_t)(p) & 0xFu) << 12)
#define A8XX_PIPE_NONE                  0u             /* 写 0 即清 aperture */
#define A8XX_PIPE_BR                    1u
#define A8XX_PIPE_BV                    2u
#define A8XX_PIPE_LPAC                  3u             /* hw_init 跳过 */
#define A8XX_PIPE_AQE0                  4u
#define A8XX_PIPE_AQE1                  5u
#define A8XX_PIPE_DDE_BR                6u
#define A8XX_PIPE_DDE_BV                7u

/* CP_APRIV_CNTL_PIPE [MESA a6xx_cp_apriv_cntl] */
#define A8XX_CP_APRIV_ICACHE            (1u << 0)
#define A8XX_CP_APRIV_RBFETCH           (1u << 1)
#define A8XX_CP_APRIV_RBPRIVLEVEL       (1u << 2)
#define A8XX_CP_APRIV_RBRPWB            (1u << 3)
#define A8XX_CP_APRIV_SCRATCHWT         (1u << 4)
#define A8XX_CP_APRIV_CDREAD            (1u << 5)
#define A8XX_CP_APRIV_CDWRITE           (1u << 6)
#define A830_CP_APRIV_BR_VALUE          0x0000006Fu    /* BR：ICACHE|RBFETCH|RBPRIVLEVEL|RBRPWB|CDREAD|CDWRITE */
#define A830_CP_APRIV_VALUE             0x0000000Fu    /* BV、AQE0/1、DDE_BR/BV */

/* CP_PROTECT_CNTL_PIPE [MESA a8xx_cp_protect_cntl] 与保护表项编码 [LNX A6XX_PROTECT_*] */
#define A8XX_CP_PROTECT_CNTL_ACCESS_PROT_EN (1u << 0)
#define A8XX_CP_PROTECT_CNTL_ACCESS_FAULT_ON_VIOL_EN (1u << 1)
#define A8XX_CP_PROTECT_CNTL_LAST_SPAN_INF_RANGE (1u << 3)
#define A8XX_CP_PROTECT_CNTL_HALT_SQE_RANGE 0xFFFF0000u
#define A830_CP_PROTECT_CNTL_VALUE      0xFFFF000Bu
/* 表项：起始 dword [17:0]、长度（end-start）[30:18]、bit31 = 读写都禁止（0 = 允许读） */
#define A8XX_CP_PROTECT_REG(start, len, noaccess) \
    (((uint32_t)(start) & 0x3FFFFu) | (((uint32_t)(len) & 0x1FFFu) << 18) | ((noaccess) ? (1u << 31) : 0u))
#define A830_CP_PROTECT_LAST_VALUE      0x80027C02u    /* KGSL gen8_0_0 第 63 项，同时写 CP_PROTECT_PIPE[15] */

/* 中断掩码（ARCH 4.8 第 15、16 步）[MESA A8XX_CP_GLOBAL_INT_MASK 等] */
#define A8XX_CP_GLOBAL_INT_HWFAULT(p)   (1u << ((uint32_t)(p) - 1u))       /* p = A8XX_PIPE_BR..DDE_BV */
#define A8XX_CP_GLOBAL_INT_SWFAULT(p)   (1u << ((uint32_t)(p) + 15u))
#define A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE 0x007F007Fu
#define A830_CP_INTERRUPT_STATUS_MASK_PIPE_VALUE   0x07E83F7Fu   /* CSF*WRAP、OPCODE/VSD/REGPROT/ILLEGAL/SMMU/VBIF、RTWROVF、LRZ* */
#define A830_CP_HW_FAULT_STATUS_MASK_PIPE_VALUE    0x0000077Fu   /* CSF*FAULT、SQEREADBURSTOVF、EVENTENGINEOVF、UCODEERROR */
#define A830_CP_SMMU_STREAM_ID_LPAC_VALUE 0x00000101u
#define A830_CP_PERFCTR_CP_SEL0_VALUE   0x00000001u    /* CP0 恒计周期 */

/* PM4 操作码与事件 [MESA adreno_pm4.xml，A7XX- 变体；A8XX 未改] */
#define A8XX_PM4_CP_NOP                 0x10u
#define A8XX_PM4_CP_WAIT_TIMESTAMP      0x14u
#define A8XX_PM4_CP_THREAD_CONTROL      0x17u
#define A8XX_PM4_CP_RESET_CONTEXT_STATE 0x1Fu
#define A8XX_PM4_CP_WAIT_FOR_IDLE       0x26u
#define A8XX_PM4_CP_WAIT_REG_MEM        0x3Cu
#define A8XX_PM4_CP_MEM_WRITE           0x3Du
#define A8XX_PM4_CP_INDIRECT_BUFFER     0x3Fu
#define A8XX_PM4_CP_EVENT_WRITE7        0x46u
#define A8XX_PM4_CP_ME_INIT             0x48u
#define A8XX_PM4_CP_SMMU_TABLE_UPDATE   0x53u          /* 按进程页表，M14 */
#define A8XX_PM4_CP_SET_MARKER          0x65u
#define A8XX_PM4_CP_SET_SECURE_MODE     0x66u
#define A8XX_PM4_CP_MEM_TO_MEM          0x73u
#define A8XX_EVENT_CCU_INVALIDATE_DEPTH 0x18u
#define A8XX_EVENT_CCU_INVALIDATE_COLOR 0x19u
#define A8XX_EVENT_LRZ_CACHE_FLUSH      0x26u          /* A5XX/A6XX 的 LRZ_FLUSH_INVALIDATE 同号 */
#define A8XX_EVENT_CACHE_CLEAN          0x31u          /* A6XX 的 0x31 是 CACHE_INVALIDATE */
#define A8XX_EVENT_CACHE_FLUSH7         0x32u
#define A8XX_EVENT_CACHE_INVALIDATE7    0x33u
#define A8XX_CP_EVENT_WRITE7_WRITE_SRC(v) (((uint32_t)(v) & 7u) << 20)
#define A8XX_CP_EVENT_WRITE7_WRITE_DST_ONCHIP (1u << 24)
#define A8XX_CP_EVENT_WRITE7_WRITE_ENABLED (1u << 27)
#define A8XX_CP_EVENT_WRITE7_IRQ        (1u << 31)
#define A8XX_CP_THREAD_BR               1u
#define A8XX_CP_THREAD_BV               2u
#define A8XX_CP_THREAD_BOTH             3u
#define A8XX_CP_THREAD_CONCURRENT_BIN_DISABLE (1u << 27)
#define A8XX_CP_THREAD_SYNC             (1u << 31)
#define A830_CP_SET_MARKER_IFPC_ENABLE  0x00000100u    /* 每次提交末尾（Linux a7xx_submit） */
#define A830_CP_SET_MARKER_IFPC_DISABLE 0x00000101u
#define A830_FENCE_EVENT                0x08000031u    /* CACHE_CLEAN|WRITE_ENABLED：BV 栅栏（ARCH 4.10） */
#define A830_FENCE_EVENT_IRQ            0x88000031u    /* 再加 IRQ：BR 栅栏，完成后 RBBM_INT_0 bit20 */

/* CP_INIT（ARCH 4.9）：环里一次写入 10 个 dword，完成判据 CP_RB_RPTR == 10 [LNX a8xx_cp_init][KGSL] */
#define A830_CP_THREAD_CONTROL_INIT     A8XX_CP_THREAD_CONCURRENT_BIN_DISABLE   /* 0x08000000 */
#define A830_CP_ME_INIT_DWORDS          7u
#define A830_CP_ME_INIT_MULTI_CONTEXT   (1u << 0)
#define A830_CP_ME_INIT_ERROR_DETECTION (1u << 1)
#define A830_CP_ME_INIT_DEFAULT_RESET   (1u << 3)
#define A830_CP_ME_INIT_NO_PERFCTR_SAVE (1u << 6)
#define A830_CP_ME_INIT_PWRUP_LIST      (1u << 8)
#define A830_CP_ME_INIT_FEATURES        0x0000014Bu
#define A830_CP_ME_INIT_HW_CONTEXTS     0x00000003u
#define A830_CP_ME_INIT_ERROR_DETECT    0x20000000u
#define A830_CP_ME_INIT_OPERATION_MODE  0x00000002u
#define A830_CP_ME_INIT_DYN_TRIPLETS    0x80000000u    /* 动态上电表是 {偏移, 值, 管线} 三元组 */
#define A830_CP_INIT_RING_DWORDS        10u            /* THREAD_CONTROL 2 + ME_INIT 8 */

/* ===================================================================================================================
 * 4. UCHE、GMEM、UBWC（ARCH 4.8 第 4–9 步、4.14.3–4.14.4）[MESA][LNX a8xx_set_ubwc_config][KGSL]
 * =================================================================================================================== */
#define A8XX_UCHE_WRITE_THRU_BASE       0x00E06u       /* reg64 */
#define A8XX_UCHE_WRITE_THRU_BASE_HI    0x00E07u
#define A8XX_UCHE_TRAP_BASE             0x00E08u       /* reg64 */
#define A8XX_UCHE_TRAP_BASE_HI          0x00E09u
#define A8XX_UCHE_CLIENT_PF             0x00E11u
#define A8XX_UCHE_CCHE_WRITE_THRU_BASE  0x00F04u       /* reg64 */
#define A8XX_UCHE_CCHE_WRITE_THRU_BASE_HI 0x00F05u
#define A8XX_UCHE_CCHE_TRAP_BASE        0x00F06u       /* reg64 */
#define A8XX_UCHE_CCHE_TRAP_BASE_HI     0x00F07u
#define A8XX_UCHE_CCHE_GC_GMEM_RANGE_MIN 0x00F08u      /* reg64 */
#define A8XX_UCHE_CCHE_GC_GMEM_RANGE_MIN_HI 0x00F09u
#define A8XX_SP_HLSQ_GC_GMEM_RANGE_MIN  0x0AE10u       /* reg64 */
#define A8XX_SP_HLSQ_GC_GMEM_RANGE_MIN_HI 0x0AE11u
#define A8XX_GRAS_NC_MODE_CNTL          0x08700u       /* BR、BV 各写 */
#define A8XX_RB_CCU_NC_MODE_CNTL        0x08E08u       /* BR */
#define A8XX_RB_GC_GMEM_PROTECT         0x08E09u       /* BR；退出安全模式后再写一次（ARCH 4.11 第 9 步） */
#define A8XX_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE 0x08E50u   /* BR */
#define A8XX_RB_CMP_NC_MODE_CNTL        0x08F00u       /* BR */
#define A8XX_SP_NC_MODE_CNTL            0x0AE02u
#define A8XX_TPL1_NC_MODE_CNTL          0x0B604u
#define A8XX_TPL1_BICUBIC_WEIGHTS_TABLE(i) (0x0B606u + (uint32_t)(i))     /* 硬件 25 个，写前 20 个；值在 A830HwInit.h */
#define A8XX_TPL1_BICUBIC_WEIGHTS_TABLE_COUNT 25u
#define A830_TPL1_BICUBIC_WEIGHTS_WRITTEN 20u

#define A830_GMEM_BASE                  0x0000000004000000ull   /* uche_gmem_alignment 64 MiB；DeviceInfo.gmem_base */
#define A830_GMEM_BYTES                 0x00C00000u    /* 12 MiB */
#define A830_UCHE_TRAP_ADDR             0x0001FFFFFFFFF000ull   /* 超出 32 位输入，天然不可映射 */
#define A830_UCHE_CLIENT_PF_VALUE       0x00000081u    /* BIT(7) | 1 */
#define A830_RB_GC_GMEM_PROTECT_VALUE   0x0C000000u
#define A830_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_VALUE 0x00000001u

/* UBWC 5.0（DT qcom,ubwc-mode=5；ubwc_5_0_hbb16）：DeviceInfo 必须报同一组（ARCH 4.14.3） */
#define A830_UBWC_VERSION               5u
#define A830_HIGHEST_BANK_BIT           16u
#define A830_MIN_ACCESS_LENGTH          32u            /* 所以 min_acc_len_64b = 0 */
#define A830_UBWC_SWIZZLE               6u             /* 二级、三级 swizzle 都开（bit1|bit2） */
#define A830_UBWC_MACROTILE_MODE        1u
#define A830_UBWC_HBB                   (A830_HIGHEST_BANK_BIT - 13u)   /* 3 */
#define A830_UBWC_HBB_LO                (A830_UBWC_HBB & 3u)
#define A830_UBWC_HBB_HI                (A830_UBWC_HBB >> 2)
#define A830_UBWC_MODE_TAG              4u             /* qcom_ubwc_version_tag */
#define A830_UBWC_UAVFLAGPRD_INV        2u
#define A830_UBWC_AMSBC                 1u
#define A830_UBWC_RGB565_PREDICATOR     1u
#define A830_GRAS_NC_MODE_CNTL_VALUE    0x00000060u    /* hbb<<5 */
#define A830_RB_CCU_NC_MODE_CNTL_VALUE  0x00000006u    /* hbb_hi<<3 | hbb_lo<<1 */
#define A830_RB_CMP_NC_MODE_CNTL_VALUE  0x00020006u    /* mode<<15 | rgb565<<2 | amsbc<<1 */
#define A830_SP_NC_MODE_CNTL_VALUE      0x00000026u    /* uavflagprd_inv<<4 | hbb_lo<<1 */
#define A830_TPL1_NC_MODE_CNTL_VALUE    0x00000006u    /* hbb_lo<<1 */

/* ===================================================================================================================
 * 5. GBIF（CX 侧，GPU 空间）[MESA][KGSL gen8_0_0_gbif_cx_regs]
 * =================================================================================================================== */
#define A8XX_GBIF_CX_CONFIG             0x03C00u
#define A8XX_GBIF_SCACHE_CNTL0          0x03C01u
#define A8XX_GBIF_SCACHE_CNTL1          0x03C02u
#define A8XX_GBIF_QSB_SIDE(i)           (0x03C03u + (uint32_t)(i))        /* SIDE0..3 */
#define A8XX_GBIF_QSB_SIDE0             0x03C03u
#define A8XX_GBIF_QSB_SIDE3             0x03C06u
#define A8XX_GBIF_HALT                  0x03C45u
#define A8XX_GBIF_HALT_ACK              0x03C46u
#define A8XX_GBIF_HALT_CLIENT           (1u << 0)
#define A8XX_GBIF_HALT_ARB              (1u << 1)
#define A830_GBIF_HALT_BOOT_VALUE       (1u << 3)      /* GMU 启动前写 BIT(3)（KGSL gen8_gmu_register_config） */
#define A830_GBIF_CX_CONFIG_VALUE       0x20023000u
#define A830_GBIF_QSB_SIDE_VALUE        0x00071E20u
#define A830_GMU_MRC_GBIF_QOS_VALUE     0x00000033u
/* GBIF_SCACHE：GPU 用 LLCC 切片 SCID（M11）。CNTL1 = 5 个 6 位字段；CNTL0 = [15:10]、[21:16]、[27:22] 三个字段 | BIT(8)
 * [KGSL _llc_configure_gpu_scid] */
#define A8XX_GBIF_SCACHE_CNTL1_SCID(s) \
    ((((uint32_t)(s) & 0x3Fu) << 24) | (((uint32_t)(s) & 0x3Fu) << 18) | (((uint32_t)(s) & 0x3Fu) << 12) | \
     (((uint32_t)(s) & 0x3Fu) << 6) | ((uint32_t)(s) & 0x3Fu))
#define A8XX_GBIF_SCACHE_CNTL0_SCID(s) \
    ((((uint32_t)(s) & 0x3Fu) << 10) | (((uint32_t)(s) & 0x3Fu) << 16) | (((uint32_t)(s) & 0x3Fu) << 22) | (1u << 8))
#define A830_GBIF_SCACHE_CNTL1_SCID9    0x09249249u
#define A830_GBIF_SCACHE_CNTL0_SCID9    0x02492500u

/* ===================================================================================================================
 * 6. GMU（GPU 空间 dword，经 gmu 窗口：字节偏移 = 4×dword − 0x37000）[KGSL gen8_reg.h][MESA a6xx_gmu.xml A8XX][BIN]
 * =================================================================================================================== */
#define A8XX_GMU_CM3_ITCM_START         0x1B400u       /* 物理 0x3D6D000；GMU VA [0x0,0x4000) */
#define A8XX_GMU_CM3_DTCM_START         0x1C400u       /* 物理 0x3D71000；GMU VA [0x10004000,0x10008000) */
#define A8XX_GMU_TCM_DWORDS             0x01000u       /* ITCM、DTCM 各 16 KiB */
#define A8XX_GMU_DTCM_CORE_FW_VERSION   (A8XX_GMU_CM3_DTCM_START + 0xFF8u)   /* 0x1D3F8；本机 0x50010019 */
#define A8XX_GMU_DTCM_PWR_FW_VERSION    (A8XX_GMU_CM3_DTCM_START + 0xFFAu)   /* 本机 0x50000112 */
#define A8XX_GMU_DTCM_HFI_VERSION       (A8XX_GMU_CM3_DTCM_START + 0xFFCu)   /* 本机 0x20070001 = HFI 2.7.1 */
#define A8XX_GMUCX_ICACHE_CONFIG        0x1F400u
#define A8XX_GMUCX_DCACHE_CONFIG        0x1F401u
#define A8XX_GMUCX_SYS_BUS_CONFIG       0x1F40Fu
#define A8XX_GMUCX_MRC_GBIF_QOS_CTRL    0x1F50Bu
#define A8XX_GMUCX_PWR_COL_KEEPALIVE    0x1F7E4u
#define A8XX_GMUCX_PWR_COL_PREEMPTION_KEEPALIVE 0x1F7E5u
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS   0x1F7E8u       /* GX 上电确认的门槛（ARCH 4.7.8） */
#define A8XX_GMUCX_RPMH_POWER_STATE     0x1F7E9u
#define A8XX_GMUCX_CX_FAL_INTF          0x1F7ECu
#define A8XX_GMUCX_CX_FALNEXT_INTF      0x1F7EDu
#define A8XX_GMUCX_CM3_SYSRESET         0x1F800u       /* 物理 0x3D7E000，gmu 窗口 +0x47000；1 = 复位 */
#define A8XX_GMUCX_CM3_BOOT_CONFIG      0x1F801u
#define A8XX_GMUCX_WDOG_CTRL            0x1F813u
#define A8XX_GMUCX_CM3_FW_INIT_RESULT   0x1F81Cu
#define A8XX_GMUCX_CM3_CFG              0x1F82Du
#define A8XX_GMUCX_AO_COUNTER_LO        0x1F840u       /* GetTimestamp：19.2 MHz，高-低-高读（ARCH 1.3 第 5 条） */
#define A8XX_GMUCX_AO_COUNTER_HI        0x1F841u
#define A8XX_GMUCX_HFI_CTRL_STATUS      0x1F980u
#define A8XX_GMUCX_HFI_QTBL_INFO        0x1F984u
#define A8XX_GMUCX_HFI_QTBL_ADDR        0x1F985u
#define A8XX_GMUCX_HFI_CTRL_INIT        0x1F986u
#define A8XX_GMUCX_GMU2HOST_INTR_SET    0x1F990u
#define A8XX_GMUCX_GMU2HOST_INTR_CLR    0x1F991u       /* 写 1 清 */
#define A8XX_GMUCX_GMU2HOST_INTR_INFO   0x1F992u       /* 原始状态，不受 MASK 影响 */
#define A8XX_GMUCX_GMU2HOST_INTR_MASK   0x1F993u       /* 1 = 屏蔽 */
#define A8XX_GMUCX_HOST2GMU_INTR_SET    0x1F994u       /* 只写：bit0 HFI 门铃，bit28..31 OOB */
#define A8XX_GMUCX_HOST2GMU_INTR_CLR    0x1F995u
#define A8XX_GMUCX_HOST2GMU_INTR_RAW_INFO 0x1F996u
#define A8XX_GMUCX_GENERAL_8            0x1F9C8u       /* 日志：GMU VA[31:12] | (字节/4K − 1) */
#define A8XX_GMUCX_GENERAL_9            0x1F9C9u       /* 日志写指针保留值，冷启动 0 */
#define A8XX_GMUCX_GENERAL_10           0x1F9CAu       /* GMU chip id */
#define A8XX_GMUCX_GENERAL_11           0x1F9CBu       /* VRB 地址（RB 模式不用） */
#define A8XX_GMUCX_POWER_COUNTER_ENABLE 0x1FC10u       /* A7XX 的 0x1F840 在 A8XX 上是 AO 计数器，不能照搬 */
#define A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0 0x1FC40u
#define A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_1 0x1FC41u
#define A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0 0x1FCA0u    /* DCVS 忙计数：19.2 MHz tick，先 H 再 L 再 H */
#define A8XX_GMUCX_POWER_COUNTER_XOCLK_H_0 0x1FCA1u
#define A8XX_GMUAO_AO_INTERRUPT_EN      0x23B03u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_CLR 0x23B04u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS 0x23B05u
#define A8XX_GMUAO_AO_HOST_INTERRUPT_MASK 0x23B06u
#define A8XX_GMUAO_RSCC_CONTROL_REQ     0x23B07u
#define A8XX_GMUAO_RSCC_CONTROL_ACK     0x23B08u
#define A8XX_GMUAO_CGC_MODE_CNTL        0x23B09u
#define A8XX_GMUAO_CGC_DELAY_CNTL       0x23B0Au
#define A8XX_GMUAO_CGC_HYST_CNTL        0x23B0Bu
#define A8XX_GMUAO_GPU_CX_BUSY_STATUS   0x23B0Cu       /* 只记录：bit30（KGSL gen8）与 bit23（Linux）【分歧】 */
#define A8XX_GMUAO_GPU_CX_BUSY_STATUS2  0x23B0Du
#define A8XX_GMUAO_GPU_CX_BUSY_MASK     0x23B0Eu
#define A8XX_GMUAO_AHB_FENCE_CTRL       0x23B10u
#define A8XX_GMUAO_AHB_FENCE_RANGE_0    0x23B11u
#define A8XX_GMUAO_AHB_FENCE_STATUS     0x23B13u       /* WPTR 围栏写检查：gmu 窗口 +0x57C4C */
#define A8XX_GMUAO_AHB_FENCE_STATUS_CLR 0x23B14u
#define A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW 0x23B15u   /* 诊断看它，不看屏蔽后的 RBBM_INT_0_STATUS */

/* 位与取值 */
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_GDSC_OFF (1u << 0)
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_CLK_OFF  (1u << 1)
#define A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF      0x00000003u   /* [1:0]==0 才算 GX 开 */
#define A830_GMU_RPMH_POWER_STATE_ACTIVE 0x0u
#define A830_GMU_RPMH_POWER_STATE_IFPC  0x3u
#define A830_GMU_RPMH_POWER_STATE_SLUMBER 0xFu          /* B6 先写 0xF */
#define A830_GMU_CX_FAL_VETO            0x1u            /* CX_FAL_INTF、CX_FALNEXT_INTF 写 1 */
#define A830_GMU_CM3_SYSRESET_ASSERT    0x1u
#define A830_GMU_CM3_SYSRESET_RELEASE   0x0u
#define A830_GMU_CM3_BOOT_CONFIG_VALUE  0x00000002u
#define A830_GMU_CM3_CFG_VALUE          0x00004052u
#define A830_GMU_CM3_CFG_NMI            (1u << 9)       /* 必须为 0 */
#define A830_GMU_FW_INIT_MASK           0x000001FFu     /* core 版本 > 0x20010004 的判据 */
#define A830_GMU_FW_INIT_READY          0x00000100u
#define A830_GMU_FW_INIT_NMI_MASK       0x00000E00u     /* 非 0 = GMU 复位/NMI 中，立即失败 */
#define A830_GMU_HFI_CTRL_STATUS_READY  (1u << 0)
#define A830_GMU_HFI_QTBL_INFO_VALUE    0x00000001u
#define A830_GMU_HFI_CTRL_INIT_VALUE    0x00000001u
#define A830_GMU_CACHE_CONFIG_VALUE     0x00000001u     /* ICACHE、DCACHE、SYS_BUS_CONFIG 都写 1 */
#define A830_GMU_CHIPID                 0x08000100u     /* GENERAL_10：ADRENO_GMU_REV(8.0.1) [KGSL] = gmu_chipid [LNX] = [BIN] */
#define A830_GMU_LOG_CFG(va, bytes)     (((uint32_t)(va) & 0xFFFFF000u) | (((uint32_t)(bytes) / 0x1000u - 1u) & 0xFFu))
#define A830_GMU_PWRCNT_XOCLK0_GPU_BUSY 0x00000020u     /* SELECT_XOCLK_0 [7:0] |= 0x20 */
#define A830_GMU_PWRCNT_XOCLK1_IFPC     0x00000004u     /* SELECT_XOCLK_1 [7:0] = 0x04 */
#define A830_GMU_PWRCNT_SELECT_MASK     0x000000FFu
#define A830_GMU_POWER_COUNTER_ENABLE_VALUE 0x00000001u
#define A830_GMU_CX_BUSY_MASK_VALUE     0xFF000000u
#define A830_GMU_CX_BUSY_KGSL           (1u << 30)      /* CXGXCPUBUSYIGNAHB [KGSL gen8] */
#define A830_GMU_CX_BUSY_LINUX          (1u << 23)      /* GPUBUSYIGNAHB [LNX] */
#define A830_GMU_CGC_MODE_VALUE         0x00020000u     /* KGSL gen8_ao_hwcg_regs */
#define A830_GMU_CGC_DELAY_VALUE        0x00010111u
#define A830_GMU_CGC_HYST_VALUE         0x00005555u
#define A830_GMU_RSCC_CONTROL_SLEEP     (1u << 0)
#define A830_GMU_RSCC_CONTROL_WAKE      (1u << 1)       /* ACK 也看 bit1 */

/* GMU2HOST_INTR_*（HFI 中断 336）[KGSL adreno_hfi.h][LNX] */
#define A830_GMU2HOST_MSGQ              (1u << 0)       /* HFI 消息到达；默认不开中断，HFI 等待用睡眠轮询 */
#define A830_GMU2HOST_SIDEMSGQ          (1u << 1)
#define A830_GMU2HOST_DBGQ              (1u << 2)
#define A830_GMU2HOST_CM3_FAULT         (1u << 15)      /* KGSL：致命 */
#define A830_GMU2HOST_CM3_FAULT_LINUX   (1u << 23)      /* Linux 定义：只记录（ARCH 1.3 第 13 条） */
#define A830_GMU2HOST_OOB_MASK          0xFFFF0000u     /* bit16..31 是 OOB 应答区 */
#define A830_GMU2HOST_MASK_RUN          0xFF7F7FF9u     /* 开放 bit1、bit2、bit15、bit23 */
#define A830_GMU2HOST_IRQ_CLEAR         0x00808006u     /* 336 上半部无条件写 CLR（ARCH 4.12.3） */
#define A830_HOST2GMU_HFI_DOORBELL      (1u << 0)

/* AO_HOST_INTERRUPT_*（GMU 中断 337）[KGSL kgsl_gmu_core.h] */
#define A830_GMU_AO_WDOG_BITE           (1u << 0)       /* 致命 */
#define A830_GMU_AO_RSCC_COMP           (1u << 1)
#define A830_GMU_AO_FENCE_ERR           (1u << 3)       /* 只记录 */
#define A830_GMU_AO_DBD_WAKEUP          (1u << 4)
#define A830_GMU_AO_HOST_AHB_BUS_ERR    (1u << 5)       /* 只记录 */
#define A830_GMU_AO_MASK_RUN            0xFFFFFFD6u     /* 开放 bit0、bit3、bit5 */

/* AHB 围栏（ARCH 1.3 第 12 条：默认 KGSL 下界 0x8A0，IFPC 关时不生效） */
#define A830_AHB_FENCE_RANGE(lo)        ((1u << 31) | (0x32u << 18) | ((uint32_t)(lo) & 0x3FFFFu))
#define A830_AHB_FENCE_RANGE_KGSL       0x80C808A0u
#define A830_AHB_FENCE_RANGE_LINUX      0x80C808C0u     /* Linux a8xx = [BIN] */
#define A830_AHB_FENCE_CTRL_ALLOW       0x0u
#define A830_AHB_FENCE_STATUS_WRITEDROPPED0 (1u << 0)
#define A830_AHB_FENCE_STATUS_WRITEDROPPED1 (1u << 1)
#define A830_AHB_FENCE_STATUS_CLR_VALUE 0x00000007u

/* OOB（gen8 非 legacy 位：set = BIT(30 − 2·req)，ack = BIT(31 − req)，clear = BIT(31 − 2·req)）[KGSL][LNX][BIN]
 * req 0 = GPU，1 = perfcounter；gen8 不支持 boot_slumber、dcvs（req ≥ 6）。set/clear 写 HOST2GMU_INTR_SET，
 * ack 在 GMU2HOST_INTR_INFO，处理完写 GMU2HOST_INTR_CLR 清除。 */
#define A830_OOB_REQ_GPU                0u
#define A830_OOB_REQ_PERFCNTR           1u
#define A830_OOB_SET(req)               (1u << (30u - 2u * (uint32_t)(req)))
#define A830_OOB_ACK(req)               (1u << (31u - (uint32_t)(req)))
#define A830_OOB_CLEAR(req)             (1u << (31u - 2u * (uint32_t)(req)))
#define A830_OOB_GPU_SET                (1u << 30)
#define A830_OOB_GPU_ACK                (1u << 31)
#define A830_OOB_GPU_CLEAR              (1u << 31)
#define A830_OOB_PERFCNTR_SET           (1u << 28)
#define A830_OOB_PERFCNTR_ACK           (1u << 30)
#define A830_OOB_PERFCNTR_CLEAR         (1u << 29)

/* ===================================================================================================================
 * 7. GPU RSCC（相对 0x03D50000 的 dword）[KGSL gen8_reg.h]
 *    主机不编程 RSCC 序列器与 PDC（ARCH 4.7）；只在强制关断、slumber、RSCC 唤醒时读这些状态。
 * =================================================================================================================== */
#define A8XX_RSCC_RSC_STATUS0_DRV0      0x00004u       /* 物理 0x3D50010 */
#define A8XX_RSCC_SEQ_BUSY_DRV0         0x00101u       /* 物理 0x3D50404 */
#define A8XX_RSCC_TCS0_DRV0_STATUS      0x0034Au       /* 物理 0x3D50D28 */
#define A8XX_RSCC_TCS_STRIDE            0x000A8u
#define A8XX_RSCC_TCS_COUNT             10u
#define A8XX_RSCC_TCS_DRV0_STATUS(n)    (A8XX_RSCC_TCS0_DRV0_STATUS + A8XX_RSCC_TCS_STRIDE * (uint32_t)(n))
#define A8XX_RSCC_TCS_IDLE              (1u << 0)
/* Mesa 表（docs/inputs/regs/a8xx_gmu_regs.txt）写的是 0x346 起，那是 A6XX/A7XX 第一版的位置；A740 族与 A8XX 要再加
 * 4（Linux a6xx_gmu_rpmh_off 的 seqmem_off），等于 KGSL gen8 的 0x34A。 */
#define A8XX_RSCC_MESA_TCS_DELTA        4u
#define A830_RSCC_SLEEP_DONE            (1u << 16)      /* RSC_STATUS0_DRV0：A830 用 bit16，A840/A850 族用 bit30 [LNX] */

/* ===================================================================================================================
 * 8. CX_MISC（KGSL 的 GPU 空间 dword；经 cx_misc 窗口：字节偏移 = 4×dword − 0x9E000）[KGSL][MESA A6XX_CX_MISC]
 * =================================================================================================================== */
#define A8XX_CX_MISC_CX_AHB_AON_CNTL    0x27810u       /* 物理 0x3D9E040；..0x27814 依次 AON/GMU/CP/VBIF_SMMU/HOST（M13） */
#define A8XX_CX_MISC_CX_AHB_GMU_CNTL    0x27811u
#define A8XX_CX_MISC_CX_AHB_CP_CNTL     0x27812u
#define A8XX_CX_MISC_CX_AHB_VBIF_SMMU_CNTL 0x27813u
#define A8XX_CX_MISC_CX_AHB_HOST_CNTL   0x27814u
#define A8XX_CX_MISC_INT_CLEAR_CMD      0x27831u       /* 可选：写全 1 */
#define A8XX_CX_MISC_INT_0_MASK         0x27833u       /* 可选：只开 bit31 GPU_CC 限频事件（INTID 112） */
#define A8XX_CX_MISC_INT_0_STATUS       0x27834u
#define A8XX_CX_MISC_TCM_RET_CNTL       0x27839u       /* 只读（A830 由 AOP 管），不写 */
#define A8XX_CX_MISC_AO_COUNTER_LO      0x27880u       /* S4 第一步用 CNTVCT 播种，每次开机一次（ARCH 4.4.2） */
#define A8XX_CX_MISC_AO_COUNTER_HI      0x27881u
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS 0x27883u       /* 只记录：bit3 GX_GDSC_POWER_OFF，bit4 GX_CLK_OFF；不作门槛 */
#define A8XX_CX_MISC_SW_FUSE_VALUE      0x27C00u       /* 只记录：SCM 之后读 */
#define A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS 0x27C05u /* 只记录：[8:0] FINALFREQLIMIT，bit24 SOFTSKUDISABLED */
#define A8XX_CX_MISC_INT_GPU_CC_IRQ     (1u << 31)
#define A8XX_CX_MISC_SW_FUSE_FASTBLEND  (1u << 0)
#define A8XX_CX_MISC_SW_FUSE_LPAC       (1u << 1)
#define A8XX_CX_MISC_SW_FUSE_RAYTRACING (1u << 2)
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS_GX_GDSC_OFF (1u << 3)
#define A8XX_CX_MISC_GFX_PWR_CLK_STATUS_GX_CLK_OFF  (1u << 4)
#define A8XX_CX_MISC_FREQ_LIMIT_MASK    0x000001FFu
#define A8XX_CX_MISC_SOFT_SKU_DISABLED  (1u << 24)
/* CX_AHB_*_CNTL = ADRENO_AHB_CNTL_DEFAULT（bit8/9/11/12）| 超时 log2(周期) [4:0]。ARCH 4.4.2 写 0x1B12（超时 2^18 周期）；
 * KGSL 对 gen8_0_1（hub 200 MHz、NOC 超时 3410 µs）按公式算出 19，即 0x1B13。两者都短于 NOC 超时、长于 1 ms 下限，
 * 这里按 ARCH 取 0x1B12，M13 实现时再定（见报告的未决问题）。 */
#define A8XX_CX_MISC_CX_AHB_CNTL_DEFAULT 0x00001B00u
#define A8XX_CX_MISC_CX_AHB_CNTL_TIMEOUT(log2_cycles) ((uint32_t)(log2_cycles) & 0x1Fu)
#define A830_CX_AHB_CNTL_VALUE          0x00001B12u

/* ===================================================================================================================
 * 9. 时钟与电源：GCC（相对 0x00100000）、GPUCC（相对 0x03D90000）、GX clkctl [CLK][HW]
 *    上电序列在 platform/sm8750/Sm8750GpuPower.c（其内部常量与此一致）；这里供断电、强制关断与主机测试引用。
 * =================================================================================================================== */
#define SM8750_GCC_GPLL0_MODE           0x00000u       /* bit31 LOCK_DET；本机 L[15:0]=0x1F、ALPHA[15:0]=0x4000 = 600 MHz */
#define SM8750_GCC_GPLL0_L_VAL          0x00010u
#define SM8750_GCC_GPLL0_ALPHA_VAL      0x00014u
#define SM8750_GCC_APCS_CLOCK_BRANCH_ENA_VOTE 0x52000u /* bit15 gcc_gpu_gpll0_clk_src，bit16 gcc_gpu_gpll0_div_clk_src */
#define SM8750_GCC_APCS_GPLL_ENA_VOTE   0x52020u       /* bit0 GPLL0 投票（系统持有，不碰） */
#define SM8750_GCC_GPU_CFG_AHB_CBCR     0x71004u       /* 关键常开，只置位；带 hwcg，CLK_OFF 不可作判据 */
#define SM8750_GCC_GPU_GEMNOC_GFX_CBCR  0x71010u       /* HALT_VOTED + hwcg；本机读到 0x80000003，因 HW_CTL 放行 [HW] */
#define SM8750_GCC_DDRSS_GPU_AXI_CBCR   0x71150u       /* HALT_SKIP，只置位 */
#define SM8750_GCC_GPLL0_VOTE_GPU       ((1u << 15) | (1u << 16))
#define SM8750_GPUCC_PLL0_MODE          0x0000u        /* bit0 OUTCTRL，bit2 RESET_N，bit31 LOCK_DET */
#define SM8750_GPUCC_PLL0_OPMODE        0x0004u        /* 0 STANDBY，1 RUN */
#define SM8750_GPUCC_PLL0_L_VAL         0x0010u
#define SM8750_GPUCC_PLL0_ALPHA_VAL     0x0014u
#define SM8750_GPUCC_PLL0_USER_CTL      0x0018u        /* 使能后 |= 0x7 */
#define SM8750_GPUCC_PLL0_USER_CTL_U    0x001Cu
#define SM8750_GPUCC_PLL0_CONFIG_CTL    0x0020u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U  0x0024u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U1 0x0028u
#define SM8750_GPUCC_HLOS1_VOTE_SMMU_CBCR 0x7000u      /* HALT_VOTED */
#define SM8750_GPUCC_XO_BCR             0x9000u
#define SM8750_GPUCC_RSCC_XO_AON_CBCR   0x9004u        /* 关键：只置位，不回读 */
#define SM8750_GPUCC_CXO_AON_CBCR       0x9008u        /* 关键：只置位，置位后读到 0x80000000 [HW] */
#define SM8750_GPUCC_DEMET_CBCR         0x9010u        /* HALT_VOTED；Linux/KGSL 不开，首版沿用实测（ARCH 1.3 第 14 条） */
#define SM8750_GPUCC_GX_BCR             0x905Cu
#define SM8750_GPUCC_GX_AHB_FF_CBCR     0x9064u        /* 关键：只置位 */
#define SM8750_GPUCC_CX_BCR             0x907Cu        /* bit0=1 表示处于复位 */
#define SM8750_GPUCC_CX_GDSCR           0x9080u
#define SM8750_GPUCC_CX_CFG_GDSCR       0x9084u        /* bit16 POWER_UP_COMPLETE，bit15 POWER_DOWN_COMPLETE */
#define SM8750_GPUCC_CX_GDS_HW_CTRL     0x9094u        /* bit31 PWR_ON：上电轮询只看这里 [HW] */
#define SM8750_GPUCC_AHB_CBCR           0x90BCu        /* HALT_DELAY：置位后延时 10 µs，不轮询 */
#define SM8750_GPUCC_SLEEP_CBCR         0x90CCu        /* 关键：只置位 */
#define SM8750_GPUCC_CX_GMU_CBCR        0x90D4u
#define SM8750_GPUCC_CXO_CBCR           0x90E4u
#define SM8750_GPUCC_HUB_CX_INT_CBCR    0x90E8u
#define SM8750_GPUCC_GMU_BCR            0x9314u
#define SM8750_GPUCC_GMU_CMD_RCGR       0x9318u        /* CFG = +4；500 MHz：CFG=0x201（源 2 = PLL0_OUT_EVEN，/1） */
#define SM8750_GPUCC_CB_BCR             0x93A0u
#define SM8750_GPUCC_CB_CBCR            0x93A4u        /* 关键：只置位 */
#define SM8750_GPUCC_RSCC_HUB_AON_CBCR  0x93A8u        /* 关键：只置位 */
#define SM8750_GPUCC_FAST_HUB_BCR       0x93E4u
#define SM8750_GPUCC_HUB_AON_CBCR       0x93E8u        /* HALT_VOTED（可选，同 demet） */
#define SM8750_GPUCC_HUB_CMD_RCGR       0x93ECu        /* CFG = +4；200 MHz：CFG=0x505（源 5 = GPLL0，/3） */
#define SM8750_RCG_CFG_OFFSET           0x0004u        /* CFG_RCGR = CMD_RCGR + 4 */
#define SM8750_GPUCC_PLL0_L_VALUE       0x00440034u    /* L=0x34、CAL_L=0x44：VCO 1000 MHz，EVEN 500 MHz */
#define SM8750_GPUCC_PLL0_ALPHA_VALUE   0x00001555u
#define SM8750_GPUCC_PLL0_USER_CTL_VALUE 0x00000400u   /* EVEN 后分频 /2 */
#define SM8750_GPUCC_PLL0_USER_CTL_U_VALUE 0x00000002u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_VALUE 0x19660387u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U_VALUE 0x098060A0u
#define SM8750_GPUCC_PLL0_CONFIG_CTL_U1_VALUE 0xB416CB20u
#define SM8750_GPUCC_PLL0_OUTPUTS       0x00000007u    /* USER_CTL |= 0x7 */
#define SM8750_GPUCC_GMU_RCG_CFG_500MHZ 0x00000201u
#define SM8750_GPUCC_HUB_RCG_CFG_200MHZ 0x00000505u
#define SM8750_CBCR_ENABLE              (1u << 0)
#define SM8750_CBCR_HW_CTL              (1u << 1)      /* hwcg 开：跳过 halt 检查 */
#define SM8750_CBCR_NOC_FSM_STATUS(v)   (((uint32_t)(v) >> 28) & 7u)   /* == SM8750_CBCR_NOC_FSM_ON 视为已开 */
#define SM8750_CBCR_NOC_FSM_ON          2u
#define SM8750_CBCR_CLK_OFF             (1u << 31)
#define SM8750_RCG_CMD_UPDATE           (1u << 0)
#define SM8750_RCG_CMD_ROOT_EN          (1u << 1)
#define SM8750_RCG_CMD_ROOT_OFF         (1u << 31)
#define SM8750_RCG_CFG_MASK             0x0010371Fu    /* SRC_DIV[4:0] | SRC_SEL[10:8] | MODE[13:12] | HW_CLK_CTRL[20] */
#define SM8750_GDSC_SW_COLLAPSE         (1u << 0)
#define SM8750_GDSC_HW_CONTROL          (1u << 1)
#define SM8750_GDSC_SW_OVERRIDE         (1u << 2)
#define SM8750_GDSC_RETAIN_FF_ENABLE    (1u << 11)
#define SM8750_GDSC_WAIT_FIELDS_MASK    0x00FFF000u
#define SM8750_GDSC_CX_WAIT_VALUES      0x00228000u    /* EN_REST=2、EN_FEW=2、CLK_DIS=8（gpu_cc_cx_gdsc）[CLK][HW] */
#define SM8750_GDSC_CX_WRITE_MASK       0x00FFF007u    /* 写 CX GDSCR 时的掩码（ARCH 4.2.1 第 4 步） */
#define SM8750_GDSC_PWR_ON              (1u << 31)
#define SM8750_GDSC_CFG_POWER_UP_COMPLETE (1u << 16)
#define SM8750_GDSC_CFG_POWER_DOWN_COMPLETE (1u << 15)   /* GX 强制关断时轮询 CFG_GDSCR 的这一位（ARCH 4.7.9 第 6 步） */
#define SM8750_PLL_MODE_OUTCTRL         (1u << 0)
#define SM8750_PLL_MODE_RESET_N         (1u << 2)
#define SM8750_PLL_MODE_LOCK_DET        (1u << 31)
#define SM8750_PLL_OPMODE_RUN           1u

/* ===================================================================================================================
 * 10. GPU SMMU（ARM MMU-500，0x03DA0000，块内字节偏移）[LNX arm-smmu.h][SOC][ARCH 4.5]
 *     全局空间由 Gunyah 仿真：写可能被忽略、回读只记录；SMR/S2CR 路由与 CB 的 SCTLR.M 才是功能门槛。
 * =================================================================================================================== */
#define A830_SMMU_PAGE_BYTES            0x1000u
#define A830_SMMU_GR0_SCR0              0x000u
#define A830_SMMU_GR0_SACR              0x010u
#define A830_SMMU_GR0_IDR0              0x020u
#define A830_SMMU_GR0_IDR1              0x024u
#define A830_SMMU_GR0_IDR2              0x028u
#define A830_SMMU_GR0_SGFAR             0x040u         /* 64 位：低 +0x40，高 +0x44 */
#define A830_SMMU_GR0_SGFAR_HI          0x044u
#define A830_SMMU_GR0_SGFSR             0x048u         /* 只记录：读到的值写回清除，复读也只记录 */
#define A830_SMMU_GR0_SGFSRRESTORE      0x04Cu
#define A830_SMMU_GR0_SGFSYNR0          0x050u
#define A830_SMMU_GR0_SGFSYNR1          0x054u
#define A830_SMMU_GR0_SGFSYNR2          0x058u
#define A830_SMMU_GR0_STLBGSYNC         0x070u
#define A830_SMMU_GR0_STLBGSTATUS       0x074u
#define A830_SMMU_GR0_SMR(n)            (0x800u + 4u * (uint32_t)(n))       /* 物理 0x3DA0800 + 4n */
#define A830_SMMU_GR0_S2CR(n)           (0xC00u + 4u * (uint32_t)(n))       /* 物理 0x3DA0C00 + 4n */
#define A830_SMMU_GR1                   0x1000u                              /* 物理 0x3DA1000 */
#define A830_SMMU_GR1_CBAR(n)           (A830_SMMU_GR1 + 4u * (uint32_t)(n))
#define A830_SMMU_GR1_CBFRSYNRA(n)      (A830_SMMU_GR1 + 0x400u + 4u * (uint32_t)(n))   /* 低 16 位 = 故障 SID */
#define A830_SMMU_GR1_CBA2R(n)          (A830_SMMU_GR1 + 0x800u + 4u * (uint32_t)(n))
/* 上下文 bank：CBn = (全局页数 + n) × 4 KiB，全局页数 = 2 << IDR1[30:28]；SM8750 为 32 页，CB0 0x3DC0000、CB2 0x3DC2000 */
#define A830_SMMU_GLOBAL_PAGES(idr1)    (2u << (((uint32_t)(idr1) >> 28) & 7u))
#define A830_SMMU_CB_OFF(global_pages, n) (((uint32_t)(global_pages) + (uint32_t)(n)) * A830_SMMU_PAGE_BYTES)
#define A830_SMMU_CB_SCTLR              0x000u
#define A830_SMMU_CB_ACTLR              0x004u
#define A830_SMMU_CB_RESUME             0x008u
#define A830_SMMU_CB_TCR2               0x010u
#define A830_SMMU_CB_TTBR0              0x020u         /* 64 位；SCTLR.M=0 时可拆两次 32 位写 */
#define A830_SMMU_CB_TTBR0_HI           0x024u
#define A830_SMMU_CB_TTBR1              0x028u
#define A830_SMMU_CB_TTBR1_HI           0x02Cu
#define A830_SMMU_CB_TCR                0x030u         /* 先于 TTBR 写 */
#define A830_SMMU_CB_CONTEXTIDR         0x034u
#define A830_SMMU_CB_MAIR0              0x038u
#define A830_SMMU_CB_MAIR1              0x03Cu
#define A830_SMMU_CB_PAR                0x050u
#define A830_SMMU_CB_FSR                0x058u         /* 只记录（复位时写 1 清）；中断处理按 FAULT 掩码判断 */
#define A830_SMMU_CB_FSRRESTORE         0x05Cu
#define A830_SMMU_CB_FAR                0x060u         /* 64 位 */
#define A830_SMMU_CB_FAR_HI             0x064u
#define A830_SMMU_CB_FSYNR0             0x068u
#define A830_SMMU_CB_FSYNR1             0x06Cu
#define A830_SMMU_CB_TLBIVA             0x600u         /* 64 位：必须单条 64 位存储（写即失效） */
#define A830_SMMU_CB_TLBIVAA            0x608u         /* 64 位：同上 */
#define A830_SMMU_CB_TLBIASID           0x610u         /* 32 位 */
#define A830_SMMU_CB_TLBIALL            0x618u         /* 32 位 */
#define A830_SMMU_CB_TLBIVAL            0x620u         /* 64 位：必须单条 64 位存储 */
#define A830_SMMU_CB_TLBIVAAL           0x628u         /* 64 位：同上 */
#define A830_SMMU_CB_TLBSYNC            0x7F0u
#define A830_SMMU_CB_TLBSTATUS          0x7F4u

/* sCR0 / sACR / IDR [LNX][SOC 实测值] */
#define A830_SMMU_SCR0_CLIENTPD         (1u << 0)      /* = 1 时拒绝启动（所有流旁路） */
#define A830_SMMU_SCR0_GFRE             (1u << 1)
#define A830_SMMU_SCR0_GFIE             (1u << 2)
#define A830_SMMU_SCR0_USFCFG           (1u << 10)     /* = 0 时记录警告 */
#define A830_SMMU_SACR_CACHE_LOCK       (1u << 26)     /* MMU-500：= 1 时写回清零后的值，回读只记录 */
#define A830_SMMU_IDR0_S1TS             (1u << 30)
#define A830_SMMU_IDR0_SMS              (1u << 27)
#define A830_SMMU_IDR0_CTTW             (1u << 14)
#define A830_SMMU_IDR0_NUMSMRG(v)       ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_IDR1_PAGESIZE_64K     (1u << 31)     /* 必须为 0（4K 页） */
#define A830_SMMU_IDR1_NUMPAGENDXB(v)   (((uint32_t)(v) >> 28) & 7u)
#define A830_SMMU_IDR1_NUMS2CB(v)       (((uint32_t)(v) >> 16) & 0xFFu)
#define A830_SMMU_IDR1_NUMCB(v)         ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_IDR2_PTFS_4K          (1u << 12)
#define A830_SMMU_IDR2_OAS(v)           (((uint32_t)(v) >> 4) & 0xFu)
#define A830_SMMU_IDR2_IAS(v)           ((uint32_t)(v) & 0xFu)            /* 第二级输入（IPA）位数，不约束第一级上下文 */
#define A830_SMMU_IDR2_UBS(v)           (((uint32_t)(v) >> 8) & 0xFu)     /* 上游总线位数 = 第一级上下文输入上限（套件按它检查） */
#define A830_SMMU_OAS_BITS(enc)         ((enc) == 0u ? 32u : (enc) == 1u ? 36u : (enc) == 2u ? 40u : \
                                         (enc) == 3u ? 42u : (enc) == 4u ? 44u : 48u)
#define A830_SMMU_OUTPUT_BITS_MAX       40u            /* NativeAdrenoGpuContext 的上限；SM8750 实际 36 */
#define A830_SMMU_SCR0_SM8750           0x002E0406u    /* [SOC] 开机值 */
#define A830_SMMU_IDR0_SM8750           0x4C017E18u    /* [SOC] S1TS、SMS、CTTW，NUMSMRG 24，无硬件 ATOS */
#define A830_SMMU_IDR1_SM8750           0x40000015u    /* [SOC] 4K 页，NUMPAGENDXB 4，NUMCB 21，NUMS2CB 0 */
#define A830_SMMU_IDR2_SM8750           0x00005511u    /* [SOC] IAS = OAS = 36 位，UBS = 48 位 */
#define A830_SMMU_SGFSR_USF             (1u << 1)      /* 未识别流（例如漏了 SID1）；结合 CP 是否挂住判断 */

/* SMR / S2CR（15 位流 ID）[LNX][ARCH 4.5.3–4.5.5] */
#define A830_SMMU_SMR_VALID             (1u << 31)
#define A830_SMMU_SMR_ID_MASK           0x00007FFFu
#define A830_SMMU_SMR(sid, mask)        (A830_SMMU_SMR_VALID | (((uint32_t)(mask) & 0x7FFFu) << 16) | ((uint32_t)(sid) & 0x7FFFu))
#define A830_SMMU_SMR_MASK_OF(smr)      (((uint32_t)(smr) >> 16) & 0x7FFFu)
#define A830_SMMU_SMR_COVERS(smr, sid)  ((((uint32_t)(smr) & A830_SMMU_SMR_VALID) != 0u) && \
    (((((uint32_t)(smr) ^ (uint32_t)(sid)) & 0x7FFFu) & ~A830_SMMU_SMR_MASK_OF(smr)) == 0u))
#define A830_SMMU_S2CR_CBNDX(v)         ((uint32_t)(v) & 0xFFu)
#define A830_SMMU_S2CR_SHCFG_NSH        (3u << 8)
#define A830_SMMU_S2CR_TYPE(v)          (((uint32_t)(v) >> 16) & 3u)
#define A830_SMMU_S2CR_TYPE_TRANS       0u
#define A830_SMMU_S2CR_TYPE_BYPASS      1u
#define A830_SMMU_S2CR_TYPE_FAULT       2u
#define A830_SMMU_S2CR_TYPE_MASK        0x00030000u
#define A830_SMMU_S2CR_PRIVCFG(v)       (((uint32_t)(v) >> 24) & 3u)
#define A830_SMMU_S2CR_FAULT_NSH        0x00020300u    /* 认领：FAULT|SHCFG=NSH；读回 (v & TYPE_MASK) == 0x20000 */
#define A830_SMMU_S2CR_TRANS_NSH(cb)    (0x00000300u | ((uint32_t)(cb) & 0xFFu))   /* 路由：translate|NSH|cb */
#define A830_SMMU_S2CR_CHECK_MASK       0x030303FFu    /* PRIVCFG|TYPE|SHCFG|CBNDX：读回按它比 */
#define A830_SMMU_S2CR_BOOT_SM8750      0x03000018u    /* [SOC][HW] 开机 24 个 S2CR 都是它（因 SMR 无效而不生效） */

/* CBAR / CBA2R / SCTLR / TCR2 / TCR / MAIR / FSR（ARCH 4.5.4 表） */
#define A830_SMMU_CBAR_TYPE_S1_TRANS_S2_BYPASS (1u << 16)
#define A830_SMMU_CBAR_S1_MEMATTR_WB    (0xFu << 12)
#define A830_SMMU_CBAR_S1_BPSHCFG_NSH   (3u << 8)
#define A830_SMMU_CBAR_VALUE            0x0001F300u    /* S1 翻译 S2 旁路、MEMATTR=WB、BPSHCFG=NSH、VMID 0 */
#define A830_SMMU_CBA2R_VA64            (1u << 0)
#define A830_SMMU_SCTLR_M               (1u << 0)
#define A830_SMMU_SCTLR_TRE             (1u << 1)
#define A830_SMMU_SCTLR_AFE             (1u << 2)
#define A830_SMMU_SCTLR_CFRE            (1u << 5)
#define A830_SMMU_SCTLR_CFIE            (1u << 6)
#define A830_SMMU_SCTLR_HUPCF           (1u << 8)
#define A830_SMMU_SCTLR_ASIDPNE         (1u << 12)     /* [SOC] 不保留 */
#define A830_SMMU_SCTLR_ENABLE          0x00001167u    /* 终止模式；中断前提 CFIE */
#define A830_SMMU_SCTLR_READBACK        0x00000167u    /* 读回容忍 bit12 为 0 */
#define A830_SMMU_TCR2_PASIZE_36        1u
#define A830_SMMU_TCR2_AS               (1u << 4)      /* 16 位 ASID */
#define A830_SMMU_TCR2_TBI0             (1u << 5)      /* [SOC] 只读为 1：读回容忍 bit5/6 */
#define A830_SMMU_TCR2_TBI1             (1u << 6)
#define A830_SMMU_TCR2_SEP_UPSTREAM     (7u << 15)
#define A830_SMMU_TCR2_VALUE            0x00038011u
#define A830_SMMU_TCR_T0SZ(n)           ((uint32_t)(n) & 0x3Fu)
#define A830_SMMU_TCR_EPD0              (1u << 7)
#define A830_SMMU_TCR_IRGN0(v)          (((uint32_t)(v) & 3u) << 8)
#define A830_SMMU_TCR_ORGN0(v)          (((uint32_t)(v) & 3u) << 10)
#define A830_SMMU_TCR_SH0(v)            (((uint32_t)(v) & 3u) << 12)
#define A830_SMMU_TCR_TG0_4K            (0u << 14)
#define A830_SMMU_TCR_T1SZ(n)           (((uint32_t)(n) & 0x3Fu) << 16)
#define A830_SMMU_TCR_A1                (1u << 22)
#define A830_SMMU_TCR_EPD1              (1u << 23)     /* GPU 运行后 CB0 的 EPD1 会被清（推测 SQE 经 aperture 写），巡检容忍 */
#define A830_SMMU_TCR_IRGN1(v)          (((uint32_t)(v) & 3u) << 24)
#define A830_SMMU_TCR_ORGN1(v)          (((uint32_t)(v) & 3u) << 26)
#define A830_SMMU_TCR_SH1(v)            (((uint32_t)(v) & 3u) << 28)
#define A830_SMMU_TCR_TG1_4K            (2u << 30)
#define A830_SMMU_RGN_WBWA              1u
#define A830_SMMU_SH_IS                 3u
#define A830_SMMU_TCR_CB0_VALUE         0xB5A03520u    /* T0SZ=T1SZ=32、WBWA、IS、4K/4K、EPD1=1（上半区空表保护） */
#define A830_SMMU_TCR_CB2_VALUE         0x80803520u    /* T0SZ=32、WBWA、IS、TG1=4K、EPD1=1 */
#define A830_SMMU_MAIR_IDX_NC           0u             /* 0x44 */
#define A830_SMMU_MAIR_IDX_WB           1u             /* 0xFF */
#define A830_SMMU_MAIR0_VALUE           0x0000FF44u    /* 与套件 ArmSmmu4KResult.mair 一致 */
#define A830_SMMU_FSR_TF                (1u << 1)
#define A830_SMMU_FSR_AFF               (1u << 2)
#define A830_SMMU_FSR_PF                (1u << 3)
#define A830_SMMU_FSR_EF                (1u << 4)
#define A830_SMMU_FSR_TLBMCF            (1u << 5)
#define A830_SMMU_FSR_TLBLKF            (1u << 6)
#define A830_SMMU_FSR_ASF               (1u << 7)
#define A830_SMMU_FSR_UUT               (1u << 8)
#define A830_SMMU_FSR_FORMAT_MASK       (3u << 9)      /* 读到 0x400 是格式字段，不是故障 */
#define A830_SMMU_FSR_SS                (1u << 30)     /* 仅 stall 模式：写 RESUME=1 终止事务 */
#define A830_SMMU_FSR_MULTI             (1u << 31)
#define A830_SMMU_FSR_FAULT_MASK        0xC00001FEu    /* 有效故障位，也是复位时写 1 清的值 */
#define A830_SMMU_RESUME_TERMINATE      1u
#define A830_SMMU_TLBSTATUS_SACTIVE     (1u << 0)
#define A830_SMMU_TLBI_ALL_VALUE        0xFFFFFFFFu    /* TLBIALL 写入值（ARCH 4.5.4 第 12 步） */
#define A830_SMMU_TLBI_PAGE_LIMIT       512u           /* ≤512 页逐页 TLBIVAL，更多用 TLBIASID（ARCH 4.6.4） */
#define A830_SMMU_TTBR(asid, pa)        ((((uint64_t)(asid) & 0xFFFFull) << 48) | ((uint64_t)(pa) & 0x0000FFFFFFFFFFFFull))
#define A830_SMMU_TLBIVA_VALUE(iova, asid) ((((uint64_t)(iova) >> 12) & 0x00000FFFFFFFFFFFull) | \
                                            (((uint64_t)(asid) & 0xFFFFull) << 48))
#define A830_SMMU_ACTLR_DEFAULT         0x00000303u    /* [SOC] 可写回；pagani-gpu-actlr 可改 */
#define A830_SMMU_ACTLR_DT              0x0000032Bu    /* DT qcom,actlr；作者写它并要求原样读回而失败 */
#define A830_SMMU_APERTURE_ARG(cb)      (0xFFFF0000u | ((uint32_t)(cb) & 0xFFFFu))   /* CP_SMMU_APERTURE 的 x2；x3..x5 = 0xFFFFFFFF */
/* 流与 bank（板级输入的期望值，ARCH 1.3 第 1、3 条）：ASID = CB 号 + 1 */
#define A830_SID_GPU                    0u             /* gfx3d_user */
#define A830_SID_LPAC                   1u             /* gfx3d_lpac：必须路由到 CB0，否则 BR/BV 卡在 PC 0xE3/0x4A */
#define A830_SID_GMU                    5u
#define A830_SMMU_SLOT_GPU              0u
#define A830_SMMU_SLOT_LPAC             3u
#define A830_SMMU_SLOT_GMU              1u
#define A830_SMMU_SLOT_RESERVED         2u             /* 留给 TZ 的安全流，顺延时跳过 */
#define A830_SMMU_CB_GPU                0u
#define A830_SMMU_CB_GMU                2u             /* 避开 CB1（annibale 写 CB1 触发同步外部中止） */
#define A830_SMMU_ASID(cb)              ((uint32_t)(cb) + 1u)

/* ===================================================================================================================
 * 11. GPU 地址空间（CB0）、PTE 与 memptrs（ARCH 4.6、4.13.1）
 * =================================================================================================================== */
#define A830_GPU_VA_SQE                 0x0000000000100000ull  /* 0x0–0xFFFFF 不映射（空指针保护） */
#define A830_GPU_VA_SQE_BYTES           0x0001C000u
#define A830_GPU_VA_AQE                 0x0000000000180000ull
#define A830_GPU_VA_AQE_BYTES           0x00007000u
#define A830_GPU_VA_RING                0x0000000000200000ull  /* 按大小对齐 */
#define A830_GPU_VA_RING_BYTES          A830_RING_BYTES
#define A830_GPU_VA_MEMPTRS             0x0000000000300000ull
#define A830_GPU_VA_PWRUP               0x0000000000301000ull
#define A830_GPU_VA_SCRATCH             0x0000000000302000ull
#define A830_GPU_VA_KERNEL_PAGE_BYTES   0x00001000u            /* memptrs、pwrup、scratch 各一页 */
#define A830_GPU_VA_GMEM                A830_GMEM_BASE         /* 0x0400_0000–0x04BF_FFFF：严禁映射 */
#define A830_GPU_VA_CLIENT_BASE         0x0000000020000000ull
#define A830_GPU_VA_CLIENT_END_4G       0x0000000100000000ull  /* pagani-gpu-va=4 与默认的退路：4 GiB 光圈（不含） */
#define A830_GPU_VA_CLIENT_END_2G       0x0000000080000000ull  /* pagani-gpu-va=2 回退 */
#define A830_GPU_VA_CLIENT_END_16G      0x0000000400000000ull  /* 默认（pagani-gpu-va=16）：34 位输入（须 IDR2.UBS ≥ 34 位，SM8750 为 48），32 个客户端窗口 */
#define A830_GPU_VA_UCHE_TRAP           A830_UCHE_TRAP_ADDR
/* PTE（4K 页描述符；ARCH 4.6.3） */
#define A830_PTE_PAGE                   0x3ull                 /* bits[1:0] = 0b11 */
#define A830_PTE_ATTRINDX(i)            (((uint64_t)(i) & 7ull) << 2)
#define A830_PTE_AP_EL0                 (1ull << 6)            /* AP[1]：非特权可访问 */
#define A830_PTE_AP_RDONLY              (1ull << 7)            /* AP[2] */
#define A830_PTE_SH_OUTER               (2ull << 8)
#define A830_PTE_SH_INNER               (3ull << 8)
#define A830_PTE_AF                     (1ull << 10)
#define A830_PTE_NG                     (1ull << 11)           /* 必须置 1 */
#define A830_PTE_PXN                    (1ull << 53)
#define A830_PTE_XN                     (1ull << 54)
#define A830_PTE_USER_RW_NC             0x0060000000000E43ull  /* WC 缓冲、GPU 写的导入页 */
#define A830_PTE_USER_RO_NC             0x0060000000000EC3ull
#define A830_PTE_KERNEL_RW_NC           0x0060000000000E03ull  /* memptrs、pwrup、scratch */
#define A830_PTE_KERNEL_RO_NC           0x0060000000000E83ull  /* ring */
#define A830_PTE_UCODE                  0x0000000000000EC3ull  /* 只读、可执行、非特权可读 */
#define A830_PTE_COHERENT_RO            0x0060000000000FC7ull  /* WB+IS */
#define A830_PTE_COHERENT_RW            0x0060000000000F47ull
/* memptrs 页（Linux struct msm_rbmemptrs 布局） */
#define A830_MEMPTRS_RPTR               0x00u                  /* BR RPTR 影子 */
#define A830_MEMPTRS_FENCE              0x04u                  /* BR 完成序号 */
#define A830_MEMPTRS_BV_RPTR            0x08u
#define A830_MEMPTRS_BV_FENCE           0x0Cu
#define A830_MEMPTRS_STATS              0x10u
/* 本机钉选固件的尺寸（只供校验与测试；哈希在 DEV/scripts/data/sm8750-gpu-inputs.json） */
#define A830_FW_HEADER_BYTES            4u                     /* SQE/AQE 文件去掉首 4 字节再拷 */
#define A830_SQE_FW_FILE_BYTES          111892u                /* gen80000_sqe.fw */
#define A830_SQE_IMAGE_BYTES            (A830_SQE_FW_FILE_BYTES - A830_FW_HEADER_BYTES)   /* 0x1B510 */
#define A830_AQE_FW_FILE_BYTES          25340u                 /* gen80000_aqe.fw */
#define A830_AQE_IMAGE_BYTES            (A830_AQE_FW_FILE_BYTES - A830_FW_HEADER_BYTES)   /* 0x62F8 */
#define A830_GMU_FW_FILE_BYTES          88896u                 /* gen80000_gmu.bin */
#define A830_ZAP_FW_FILE_BYTES          12088u                 /* gen80000_zap.mbn = 0x2F38 */
#define A830_ZAP_PAS_ID                 13u
#define A830_ZAP_MEM_SETUP_BYTES        0x00001000u            /* PAS_MEM_SETUP(13, 0x9B09A000, 0x1000) */
#define A830_ZAP_METADATA_BYTES         0x00000FCCu            /* [0,0x94) + [0x2000,0x2F38) */

/* ===================================================================================================================
 * 12. GMU 地址空间（CB2，经 SID5）与固件格式（ARCH 4.7.1–4.7.2）[KGSL gen8_gmu_parse_fw]
 * =================================================================================================================== */
#define A830_GMU_VA_ITCM                0x00000000u            /* TCM，寄存器写入，不映射 */
#define A830_GMU_ITCM_BYTES             0x00004000u
#define A830_GMU_VA_DTCM                0x10004000u            /* TCM，寄存器写入，不映射 */
#define A830_GMU_DTCM_BYTES             0x00004000u
#define A830_GMU_VA_PERSIST             0x60000000u            /* 覆盖两块 PERSIST（各 4K），只在首次分配时清零 */
#define A830_GMU_PERSIST_BYTES          0x00004000u
#define A830_GMU_VA_LOG                 0x60004000u            /* 16 KiB（Linux/作者）；KGSL 用 64 KiB */
#define A830_GMU_LOG_BYTES              0x00004000u
#define A830_GMU_VA_HFI                 0x60008000u            /* 队列表 + 3 个队列 */
#define A830_GMU_HFI_BYTES              0x00004000u
#define A830_GMU_VA_DEBUG               0x60400000u            /* 28 KiB，固件不要求，不分配 */
#define A830_GMU_FW_BLOCK_HDR_BYTES     16u                    /* {u32 addr, size, type, value} */
#define A830_GMU_FW_TYPE_PREALLOC       1u                     /* size==0 的元数据块：GMU VA addr 处要 value 字节 */
#define A830_GMU_FW_TYPE_PREALLOC_PERSIST 7u
#define A830_GMU_FW_PAD_VALUE           0xEFBEADDEu            /* 数据块的 type/value 填充值，忽略 */
#define A830_GMU_ITCM_BOOT_WORD0        0x10007F80u            /* 引导桩初始 SP；ITCM 前 4 字 0x10007F80 0x105 0x145 0x159 */
#define A830_GMU_ITCM_BOOT_WORD1        0x00000105u            /* 复位向量 */
#define A830_GMU_CORE_FW_VERSION        0x50010019u            /* 5.1.25 */
#define A830_GMU_PWR_FW_VERSION         0x50000112u
#define A830_GMU_HFI_VERSION            0x20070001u            /* HFI 2.7.1 */
#define A830_GMU_VER_MAJOR(v)           (((uint32_t)(v) >> 28) & 0xFu)
#define A830_GMU_VER_MINOR(v)           (((uint32_t)(v) >> 16) & 0xFFFu)
#define A830_GMU_VER_STEP(v)            ((uint32_t)(v) & 0xFFFFu)
#define A830_GMU_CORE_NEW_INIT_AFTER    0x20010004u            /* core 大于它：FW_INIT_RESULT 用 (v & 0x1FF) == 0x100 */
#define A830_GMU_HFI_TABLE_FORMAT_MIN   0x20060001u            /* HFI ≥ 它：H2F_MSG_TABLE 表格式 */
#define A830_GMU_HFI_V5_MINOR_ABOVE     4u                     /* HFI 小版本 > 4：FEATURE/GET/SET 应答为 v5 格式 */

/* ===================================================================================================================
 * 13. HFI（共享内存在 GMU VA 0x60008000，16 KiB）[KGSL adreno_hfi.h、adreno_gen8_hfi.c][LNX a6xx_hfi.*][ARCH 4.7.5–4.7.6]
 * =================================================================================================================== */
#define A830_HFI_HDR(id, type, dwords, seq) \
    ((((uint32_t)(seq) & 0xFFFu) << 20) | (((uint32_t)(type) & 0xFu) << 16) | \
     (((uint32_t)(dwords) & 0xFFu) << 8) | ((uint32_t)(id) & 0xFFu))
#define A830_HFI_HDR_ID(h)              ((uint32_t)(h) & 0xFFu)
#define A830_HFI_HDR_DWORDS(h)          (((uint32_t)(h) >> 8) & 0xFFu)     /* 含头，最大 255 */
#define A830_HFI_HDR_TYPE(h)            (((uint32_t)(h) >> 16) & 0xFu)
#define A830_HFI_HDR_SEQ(h)             (((uint32_t)(h) >> 20) & 0xFFFu)
#define A830_HFI_HDR_RECORD             (1u << 19)              /* 比较 ACK 头前两边都先清掉 */
#define A830_HFI_MSG_CMD                0u
#define A830_HFI_MSG_ACK                1u
/* 消息号（H2F 主机发，F2H 固件发）。不发 INIT(0)、FW_VER(1)、PERF_TBL(4)（只属 legacy 或 HFI < 2.6.1） */
#define A830_HFI_H2F_BW_VOTE_TBL        3u
#define A830_HFI_H2F_ACD_TBL            7u
#define A830_HFI_H2F_CLX_TBL            8u
#define A830_HFI_H2F_START              10u
#define A830_HFI_H2F_FEATURE_CTRL       11u
#define A830_HFI_H2F_GET_VALUE          12u
#define A830_HFI_H2F_SET_VALUE          13u
#define A830_HFI_H2F_CORE_FW_START      14u
#define A830_HFI_H2F_TABLE              15u
#define A830_HFI_H2F_GX_BW_PERF_VOTE    30u
#define A830_HFI_H2F_FW_HALT            32u
#define A830_HFI_H2F_PREPARE_SLUMBER    33u
#define A830_HFI_F2H_MEM_ALLOC          20u             /* RB 模式不支持：收到即以原因码 22 失败 */
#define A830_HFI_F2H_ERR                100u            /* {hdr, code, data[16]}，致命 */
#define A830_HFI_F2H_DEBUG              101u
#define A830_HFI_F2H_LOG_BLOCK          102u
#define A830_HFI_F2H_GMU_CNTR_REGISTER  110u            /* RB 模式不支持：同 MEM_ALLOC */
#define A830_HFI_F2H_GMU_CNTR_RELEASE   111u
#define A830_HFI_TABLE_BW_VOTE          0u
#define A830_HFI_TABLE_GPU_PERF         1u
#define A830_HFI_TABLE_ACD              3u
#define A830_HFI_FEATURE_IFPC           9u
#define A830_HFI_FEATURE_BCL            11u
#define A830_HFI_FEATURE_ACD            12u
#define A830_HFI_FEATURE_CLX            21u
#define A830_HFI_VALUE_LOG_EVENT_ON     112u
#define A830_HFI_VALUE_GMU_AB_VOTE      122u            /* GET_VALUE：v5 word2==1 表示支持 AB 投票 */
/* v5 应答（FEATURE_CTRL/GET_VALUE/SET_VALUE，HFI 小版本 > 4）：word2 返回值、word3 错误码；其他消息 word2 是错误码 */
#define A830_HFI_V5_SUCCESS             0u
#define A830_HFI_V5_ERROR_TIMEOUT       6u
#define A830_HFI_V5_ERROR_NOT_SUPPORTED 7u
#define A830_HFI_V5_ERROR_NO_ENTRY      8u              /* 未定义的消息（ARCH 4.7.5 说的“8 不支持”即此值） */
#define A830_HFI_IFPC_HYSTERESIS        0x00001680u     /* 5760 XO = 300 µs（P2 才开 IFPC） */
#define A830_HFI_INVALID_DCVS_IDX       0xFFu           /* freq = 0xFF 表示不变 */
#define A830_HFI_BW_NO_AB               0xFFFF0000u     /* bw 字段高 16 位：AB 无效 */
#define A830_HFI_BW_UNCHANGED           0xFFFF00FFu     /* bw = 它表示不变 */
#define A830_HFI_GX_BW_PERF_ACK_BLOCK   1u              /* GX_BW_PERF_VOTE 的 ack_type */
/* 消息长度（dword，含头）与设计给出的头（ARCH 4.7.6） */
#define A830_HFI_PERF_TABLE_DWORDS(n_gx, n_cx) (3u + 2u + 3u * (uint32_t)(n_gx) + 2u + 2u * (uint32_t)(n_cx))  /* 12 档 + CX 3 档 = 49 */
#define A830_HFI_BW_TABLE_DWORDS        160u            /* 1 + 5 + 6 + 2×6 + 8 + 16×8 */
#define A830_HFI_BW_MAX_CNOC_CMDS       6u
#define A830_HFI_BW_MAX_CNOC_LEVELS     2u
#define A830_HFI_BW_MAX_DDR_CMDS        8u
#define A830_HFI_BW_MAX_LEVELS          16u
#define A830_HFI_ACD_TABLE_DWORDS       37u             /* {hdr, version=1, enable_by_level, stride=1, num_levels, data[32]} */
#define A830_HFI_ACD_ENABLE_BY_LEVEL    0x00000FF0u     /* 11 档表：GMU 档 4..11 有 ACD 值 */
#define A830_HFI_FEATURE_CTRL_DWORDS    4u
#define A830_HFI_GET_VALUE_DWORDS       3u
#define A830_HFI_CORE_FW_START_DWORDS   2u
#define A830_HFI_START_DWORDS           1u
#define A830_HFI_GX_BW_PERF_VOTE_DWORDS 4u              /* {hdr, ack_type, freq, bw} */
/* 队列表（本驱动默认布局；只在首个 ACK 都收不到时改试 KGSL 布局） */
#define A830_HFI_QTBL_HDR_DWORDS        6u              /* version 0, size, qhdr0_offset 6, qhdr_size 12, num_q 3, num_active_q 3 */
#define A830_HFI_QTBL_SIZE_BYTES        168u            /* Linux 写字节数：(6 + 3×12)×4；固件不依赖 */
#define A830_HFI_QHDR_DWORDS            12u
#define A830_HFI_QHDR_STATUS            0u              /* 队列头字段下标 */
#define A830_HFI_QHDR_START_ADDR        1u
#define A830_HFI_QHDR_TYPE              2u
#define A830_HFI_QHDR_QUEUE_SIZE        3u
#define A830_HFI_QHDR_MSG_SIZE          4u
#define A830_HFI_QHDR_DROPPED           5u
#define A830_HFI_QHDR_RX_WATERMARK      6u
#define A830_HFI_QHDR_TX_WATERMARK      7u
#define A830_HFI_QHDR_RX_REQUEST        8u
#define A830_HFI_QHDR_TX_REQUEST        9u
#define A830_HFI_QHDR_READ_INDEX        10u
#define A830_HFI_QHDR_WRITE_INDEX       11u
#define A830_HFI_QUEUE_COUNT            3u
#define A830_HFI_QUEUE_DWORDS           1024u           /* 4 KiB */
#define A830_HFI_QUEUE_ID_CMD           0u
#define A830_HFI_QUEUE_ID_MSG           1u
#define A830_HFI_QUEUE_ID_DBG           2u
#define A830_HFI_QUEUE_PRIORITY         10u
#define A830_HFI_QUEUE_TYPE(prio, id)   ((((uint32_t)(prio) & 0xFFu) << 8) | ((uint32_t)(id) & 0xFFu))   /* 0xA00/0xA01/0xA02 */
#define A830_HFI_QUEUE_OFFSET(id)       (0x1000u + 0x1000u * (uint32_t)(id))     /* cmd +0x1000、msg +0x2000、dbg +0x3000 */
#define A830_HFI_KGSL_QUEUE_OFFSET(id)  (848u + 4096u * (uint32_t)(id))          /* 备选布局（KGSL） */
#define A830_HFI_QUEUE_ENABLED          1u
#define A830_HFI_FILL_WORD              0xFAFAFAFAu     /* 不足 4 dword 的倍数时填充 */

/* ===================================================================================================================
 * 14. RPMh 票的编码与 DDR 档（ARCH 4.3.2、4.7.7）[LNX tcs.h、bcm-voter.c、sm8750.c][KGSL adreno_rpmh.c、adreno_gen8_rpmh.c]
 *     发送与 cmd-db 解析在 platform/sm8750/Sm8750Rpmh.*；两种 BCM 用途（GMU 带宽表、主机票）不能混用。
 * =================================================================================================================== */
#define A830_BCM_TCS_CMD(commit, valid, x, y) \
    ((((uint32_t)(commit) & 1u) << 30) | (((uint32_t)(valid) & 1u) << 29) | \
     (((uint32_t)(x) & 0x3FFFu) << 14) | ((uint32_t)(y) & 0x3FFFu))
#define A830_BCM_VOTE_MAX               0x00003FFFu
#define A830_ARC_VOTE(pri_idx, sec_idx, vlvl) \
    ((((uint32_t)(vlvl) & 0xFFFFu) << 16) | (((uint32_t)(sec_idx) & 0xFFu) << 8) | ((uint32_t)(pri_idx) & 0xFFu))
#define A830_DEP_VOTE(cx_idx, mx_idx)   (0xFFFFC000u | (((uint32_t)(mx_idx) & 0x3Fu) << 8) | ((uint32_t)(cx_idx) & 0xFFu))  /* KGSL，默认 */
#define A830_DEP_VOTE_LINUX(cx_idx, mx_idx) (0x0FFFC000u | (((uint32_t)(mx_idx) & 0x3Fu) << 8) | ((uint32_t)(cx_idx) & 0xFFu))  /* pagani-gpu-hfi bit0 */
#define A830_DEP_VOTE_OFF               0xFFFFFFFFu     /* GMU 档 0（关）的依赖票 */
#define A830_DEP_CX_NONE                0xFFu           /* 本机 DT 没有 qcom,cx-level */
#define A830_ARC_LOW_SVS                0x40u           /* pagani-gpu-rails=0 时取首个 vlvl ≥ 它的 hlvl */
#define A830_ACV_GPU_PERFMODE           (1u << 2)       /* 只用于 GMU 带宽表（第 7 级起） */
#define A830_ACV_HLOS_ENABLE            (1u << 0)       /* 只用于主机票（Linux sm8750 bcm_acv.enable_mask） */
#define A830_ACV_PERFMODE_KBPS          10687500u       /* MHZ_TO_KBPS(2736, 4) = DDR 第 7 级 */
#define A830_CN0_VOTE_ON                0x60000001u     /* 主机 CN0 票 = GMU CNOC 表第 1 级 */
#define A830_CN0_VOTE_OFF               0x40000000u     /* 只出现在 GMU CNOC 表第 0 级，主机票里永不出现 */
#define A830_SH0_BUSWIDTH               16u             /* Linux a8xx_catalog A830 bcms */
#define A830_MC0_BUSWIDTH               4u
#define A830_DDR_LEVELS                 12u
#define A830_DDR_BOOT_LEVEL             11u             /* pagani-gpu-ddr 默认（作者实测）；底线默认等于它 */
#define A830_DDR_TOP_KBPS               18597656u       /* 第 11 级 */
#define A830_DDR_CHANNELS               4u              /* KGSL num_ddr_channels：AB 量化用 */
#define A830_GMU_COMMON_LEVELS          11u             /* 各 bin 共有的 ≤900 MHz 档 */
#define A830_GMU_INITIAL_LEVEL          2u              /* 222 MHz；GMU 档 = 11 − DT 序号，档 0 = 关 */
#define A830_GMU_INITIAL_BUS            2u
#define A830_XO_HZ                      19200000u

/* ===================================================================================================================
 * 15. SCM 取值（ARCH 4.4.1；SMC 功能号与调用层在 platform/sm8750/Sm8750Scm.h）
 * =================================================================================================================== */
#define A830_SCM_GPU_REQ_ALWAYS_EN      (1u << 0)
#define A830_SCM_GPU_REQ_BCL_EN         (1u << 1)       /* 先不请求（需要配套 HFI 表） */
#define A830_SCM_GPU_REQ_CLX_EN         (1u << 2)       /* 先不请求 */
#define A830_SCM_GPU_REQ_TSENSE_EN      (1u << 3)
#define A830_SCM_GPU_INIT_REQ           0x00000009u     /* ALWAYS_EN|TSENSE_EN；成功 x0 ∈ {0, −4}，不看 x1 [HW] */

/* ===================================================================================================================
 * 16. 中断（GIC INTID = SPI + 32；板级输入的期望值）[DT][ARCH 4.12.2]
 * =================================================================================================================== */
#define A830_IRQ_GPU                    332u            /* kgsl_3d0_irq，电平；唯一硬依赖 */
#define A830_IRQ_CX_HOST                112u            /* cx_host_irq，电平，可选 */
#define A830_IRQ_GMU_HFI                336u            /* 电平，可选 */
#define A830_IRQ_GMU                    337u            /* 电平，可选 */
#define A830_IRQ_SMMU_GLOBAL            706u            /* 首版不挂 */
#define A830_IRQ_SMMU_CB(n)             (710u + (uint32_t)(n))   /* CB0..CB3 = 710..713，电平，可选 */
#define A830_IRQ_SCM_WAITQ              994u            /* 边沿，可选 */
#define A830_IRQ_MDSS                   115u            /* 显示 TE（M12，显示侧） */
#define A830_IRQ_STORM_GPU              1000u           /* 连续无进展次数阈值：332 */
#define A830_IRQ_STORM_OTHER            64u             /* 其余电平中断 */

/* ===================================================================================================================
 * 17. 等待上限与步进（微秒）[ARCH 3.4、4.x][KGSL][LNX]；全部为睡眠轮询，启动期之外不忙等
 * =================================================================================================================== */
#define A830_T_GDSC_US                  2000u
#define A830_T_PLL_LOCK_US              1500u
#define A830_T_RCG_US                   500u
#define A830_T_BRANCH_US                500u
#define A830_T_RPMH_TCS_POLL_US         1000u           /* apps DRV-2 TCS：每 1 ms 一次，最多 2000 次 */
#define A830_T_RPMH_TCS_POLLS           2000u
#define A830_T_SCM_US                   1000000u        /* 每个 SMC 请求总预算 */
#define A830_T_SCM_EBUSY_SLEEP_US       30000u
#define A830_SCM_EBUSY_RETRIES          20u
#define A830_T_SMMU_TLBSYNC_US          10000u          /* 先自旋 10 次，再 1/2/4… µs 退避 */
#define A830_SMMU_TLBSYNC_SPINS         10u
#define A830_T_FW_INIT_US               100000u         /* B7 */
#define A830_T_HFI_INIT_US              100000u         /* B8，设计档 */
#define A830_T_HFI_INIT_ANNIBALE_US     500000u         /* B8，annibale 档（kernel-sequences 5.2 第 4 步、第 14 节第 22 行，K/adreno8_hfi.c:345） */
#define A830_T_HFI_ACK_US               1000000u        /* 每条 HFI（KGSL HFI_RSP_TIMEOUT） */
#define A830_T_OOB_US                   100000u
#define A830_T_GX_ON_US                 1000u           /* OOB 后 GX 上电确认，10 µs 步进 */
#define A830_T_GX_ON_STEP_US            10u
#define A830_T_RSCC_US                  100000u         /* RSCC 睡眠/唤醒各步 */
#define A830_T_RSCC_TCS_FORCE_OFF_US    1000u           /* 强制关断：TCS0..9 各等 ≤1 ms，超时不判失败 */
#define A830_T_RSCC_TCS_SLUMBER_US      2000u           /* slumber（P1）：各 2 ms */
#define A830_T_GX_GDSC_OFF_US           2000u           /* 强制关断第 6 步轮询 CFG_GDSCR bit15 */
#define A830_T_GBIF_HALT_US             100000u
#define A830_T_LOWEST_IDLE_US           100000u
#define A830_T_CX_IDLE_US               100000u
#define A830_T_CP_IDLE_US               2000000u        /* CP_ME_INIT、SET_SECURE_MODE 后的空闲判据 */
#define A830_T_CGC_P2S_US               10u
#define A830_T_SELFTEST_US              100000u         /* S8 栅栏中断自检、V9b/V9c 各项 */
#define A830_T_LLCC_US                  100u            /* LLCC_STATUS_READ_DELAY */
#define A830_WPTR_FENCE_RETRY_US        10u             /* WPTR 围栏写：WRITEDROPPED0 置位就 10 µs 后重写 */
#define A830_WPTR_FENCE_RETRIES         200u            /* 200 次仍失败返回错误并进入恢复 */
#define A830_WPTR_FENCE_LOG_AFTER       100u
#define A830_POLL_STEP_US               100u            /* 通用睡眠轮询步进 */
#define A830_FENCE_WAIT_SLICE_US        16000u          /* 栅栏等待的保险时钟，只防丢中断 */
#define A830_FENCE_POLL_SLICE_US        1000u           /* 332 未挂、被风暴保护关掉或退回轮询时，栅栏等待按此间隔轮询 */

/* ===================================================================================================================
 * 18. 其他 SoC 块：LLCC v6（M11）、TSENS（M11）、AOSS QMP（M3 可选）[LNX llcc-qcom.c、tsens-v2.c、qcom_aoss.c][DT][ARCH 4.15–4.17]
 *     平台层（platform/sm8750）保持自包含，可以不包含本文件；这里的值是同一组事实的唯一记录。
 * =================================================================================================================== */
#define SM8750_LLCC0_PHYS               0x24800000ull   /* 4 个通道：0x24800000、0x25800000、0x24C00000、0x25C00000，各 2 MiB */
#define SM8750_LLCC_BCAST_OR_PHYS       0x26800000ull
#define SM8750_LLCC_BCAST_AND_PHYS      0x26C00000ull
#define SM8750_LLCC_WINDOW_BYTES        0x00200000u
#define SM8750_LLCC_V6_COMMON_HW_INFO   0x64000u        /* 广播 OR 上读，期望 ≥ 0x06000000 */
#define SM8750_LLCC_V6_COMMON_STATUS0   0x6400Cu        /* llcc0 上读，[31:28] = bank 数（期望 4） */
#define SM8750_LLCC_VERSION_6           0x06000000u
#define SM8750_LLCC_NUM_BANKS(status0)  (((uint32_t)(status0) >> 28) & 0xFu)
#define SM8750_LLCC_V6_ATTR0(s)         (0x41000u + 64u * (uint32_t)(s))   /* res_ways */
#define SM8750_LLCC_V6_ATTR1(s)         (0x41008u + 64u * (uint32_t)(s))   /* bonus_ways */
#define SM8750_LLCC_V6_ATTR2(s)         (0x41010u + 64u * (uint32_t)(s))   /* cache_mode | probe<<4 | fixed<<8 | prio<<12 */
#define SM8750_LLCC_V6_ATTR3(s)         (0x41014u + 64u * (uint32_t)(s))   /* max_cap 字节 / bank 数 >> 6 */
#define SM8750_LLCC_V6_WRS_EN           0x42080u        /* 位 = 切片号 */
#define SM8750_LLCC_V6_WRS_CACHEABLE_EN 0x42088u
#define SM8750_LLCC_TRP_ACT_CTRL(s)     (0x1000u * (uint32_t)(s))          /* 写 0x3（ACTIVATE<<1|TRIG），再写 0x2 */
#define SM8750_LLCC_TRP_STATUS(s)       (0x1000u * (uint32_t)(s) + 4u)     /* AND 基址 bit4 ACT_COMPLETE；OR 基址 bit1 DEACTIVATE 清零 */
#define SM8750_LLCC_TRP_ACT_CLEAR(s)    (0x1000u * (uint32_t)(s) + 8u)     /* 写 1 */
#define SM8750_LLCC_ACT_TRIG            (1u << 0)
#define SM8750_LLCC_ACT_OPCODE_ACTIVATE (1u << 1)       /* opcode 1 << 1 */
#define SM8750_LLCC_STATUS_ACT_COMPLETE (1u << 4)
#define SM8750_LLCC_STATUS_DEACTIVATE   (1u << 1)
#define SM8750_LLCC_ATTR2_FIXED_SIZE    (1u << 8)
#define SM8750_LLCC_ATTR2_PRIORITY(p)   (((uint32_t)(p) & 7u) << 12)
#define SM8750_LLCC_ATTR3_MAX_CAP(kib, banks) (((uint32_t)(kib) * 1024u / (uint32_t)(banks)) >> 6)
#define SM8750_LLCC_SCID_CPUSS          1u              /* 5120 KiB，固件 activate_on_init（只读看状态） */
#define SM8750_LLCC_SCID_GPU            9u              /* 5632 KiB，prio 1，fixed，bonus 全开，write_scid(_cacheable)_en */
#define SM8750_LLCC_SCID_GPUHTW         11u             /* 512 KiB，prio 1，fixed，bonus 全开 */
#define SM8750_LLCC_SCID_WRCACHE        31u
#define SM8750_LLCC_GPU_MAX_CAP_KIB     5632u
#define SM8750_LLCC_GPUHTW_MAX_CAP_KIB  512u
#define SM8750_LLCC_ATTR2_GPU_VALUE     0x00001100u     /* fixed<<8 | prio(1)<<12 */
#define SM8750_LLCC_ATTR3_GPU_VALUE     0x00005800u     /* 5632 KiB / 4 bank */
#define SM8750_LLCC_ATTR3_GPUHTW_VALUE  0x00000800u
#define SM8750_TSENS_TM_SN_STATUS(n)    (0xA0u + 4u * (uint32_t)(n))       /* gpuss-0..7 = tsens2 传感器 1..8 */
#define SM8750_TSENS_STATUS_VALID       (1u << 21)
#define SM8750_TSENS_STATUS_TEMP_MASK   0x00000FFFu     /* 有符号 12 位，单位 0.1 °C */
#define SM8750_TSENS_GPU_SENSOR_FIRST   1u
#define SM8750_TSENS_GPU_SENSOR_LAST    8u
#define SM8750_AOSS_QMP_MAGIC           0x4D41494Cu     /* 描述符 +0x00 */
#define SM8750_AOSS_QMP_VERSION         1u              /* 描述符 +0x04 */
#define SM8750_AOSS_QMP_MCORE_MBOX_SIZE 0x34u           /* 描述符内字节偏移 */
#define SM8750_AOSS_QMP_MCORE_MBOX_OFFSET 0x38u
#define SM8750_AOSS_QMP_MSG_BYTES       64u             /* 零填充字符串写到 mbox+4，长度写 mbox+0（Linux QMP_MSG_LEN） */
#define SM8750_IPCC_SEND_ID             0x0Cu           /* AOSS 门铃：写 client 0 / signal 0 = 0 */

/* ===================================================================================================================
 * 19. 显示（DPU 12.0）与 PKX110 面板：本驱动不访问；供 PD 的 DpuProbe、D0/D2 翻页参考 [DPU][DT][ARCH 5.3]
 *     LDT 的 qcom,sde-kms 以 0xAE00000 为基，Linux 目录以 0xAE01000 为基，二者绝对地址一致。
 * =================================================================================================================== */
#define SM8750_MDSS_PHYS                0x0AE00000ull
#define SM8750_MDSS_HW_INTR_STATUS      0x010u          /* bit0 = MDP */
#define SM8750_MDP_PHYS                 0x0AE01000ull
#define SM8750_MDP_INTR_EN              0x010u
#define SM8750_MDP_INTR_STATUS          0x014u
#define SM8750_MDP_INTR_CLEAR           0x018u
#define SM8750_MDP_INTR_INTF1_UNDERRUN  (1u << 26)
#define SM8750_MDP_INTR_INTF1_VSYNC     (1u << 27)
#define SM8750_MDP_SSPP_VIG(n)          (0x04000u + 0x2000u * (uint32_t)(n))   /* MDP 内偏移；n=0..3：0xAE05000.. */
#define SM8750_MDP_SSPP_DMA(n)          (0x24000u + 0x2000u * (uint32_t)(n))   /* n=0..5：0xAE25000.. */
#define SM8750_SSPP_SRC_SIZE            0x000u
#define SM8750_SSPP_SRC_XY              0x008u
#define SM8750_SSPP_OUT_SIZE            0x00Cu
#define SM8750_SSPP_SRC0_ADDR           0x014u
#define SM8750_SSPP_SRC1_ADDR           0x018u
#define SM8750_SSPP_SRC_YSTRIDE0        0x024u
#define SM8750_SSPP_SRC_FORMAT          0x030u
#define SM8750_SSPP_SRC_OP_MODE         0x038u
#define SM8750_SSPP_FETCH_CONFIG        0x048u
#define SM8750_SSPP_SRC_ADDR_SW_STATUS  0x070u
#define SM8750_SSPP_SRC_XY_REC1         0x168u
#define SM8750_SSPP_SRC_SIZE_REC1       0x16Cu
#define SM8750_SSPP_MULTIRECT_OPMODE    0x170u
#define SM8750_MDP_CTL(n)               (0x15000u + 0x1000u * (uint32_t)(n))   /* CTL0 = 0xAE16000 */
#define SM8750_CTL_TOP                  0x014u
#define SM8750_CTL_FLUSH                0x018u
#define SM8750_CTL_START                0x01Cu
#define SM8750_CTL_INTF_ACTIVE          0x0F4u
#define SM8750_CTL_FETCH_PIPE_ACTIVE    0x0FCu
#define SM8750_CTL_PIPE_ACTIVE          0x12Cu          /* DPU ≥ 12 */
#define SM8750_CTL_LAYER_ACTIVE         0x130u          /* DPU ≥ 12 */
#define SM8750_CTL_FLUSH_VIG0           (1u << 0)
#define SM8750_CTL_FLUSH_VIG1           (1u << 1)
#define SM8750_CTL_FLUSH_VIG2           (1u << 2)
#define SM8750_CTL_FLUSH_VIG3           (1u << 18)
#define SM8750_CTL_FLUSH_DMA0           (1u << 11)
#define SM8750_CTL_FLUSH_DMA1           (1u << 12)
#define SM8750_CTL_FLUSH_DMA2           (1u << 24)
#define SM8750_CTL_FLUSH_DMA3           (1u << 25)
#define SM8750_CTL_FLUSH_DMA4           (1u << 13)
#define SM8750_CTL_FLUSH_DMA5           (1u << 14)
#define SM8750_MDP_INTF1                0x35000u        /* = 0xAE36000，DSI0（sde-intf-off 0x36000） */
#define SM8750_INTF_TIMING_ENGINE_EN    0x000u
#define SM8750_INTF_CONFIG              0x004u
#define SM8750_INTF_FRAME_LINE_COUNT_EN 0x0A8u
#define SM8750_INTF_FRAME_COUNT         0x0ACu
#define SM8750_INTF_LINE_COUNT          0x0B0u
#define SM8750_INTF_STATUS              0x26Cu
#define SM8750_INTF_TEAR_MDP_VSYNC_SEL  0x280u
#define SM8750_INTF_TEAR_TEAR_CHECK_EN  0x284u
#define SM8750_INTF_TEAR_SYNC_CONFIG_VSYNC 0x288u       /* [18:0] vsync_count，bit19 计数使能，bit20 外部 TE */
#define SM8750_INTF_TEAR_SYNC_CONFIG_HEIGHT 0x28Cu
#define SM8750_INTF_TEAR_VSYNC_INIT_VAL 0x294u
#define SM8750_INTF_TEAR_INT_COUNT_VAL  0x298u          /* [31:16] 读指针帧计数（每个 TE +1），[15:0] 行计数 */
#define SM8750_INTF_TEAR_START_POS      0x2A0u
#define SM8750_INTF_TEAR_RD_PTR_IRQ     0x2A4u
#define SM8750_INTF_TEAR_LINE_COUNT     0x2B0u          /* 写指针行计数 */
#define SM8750_INTF_TEAR_AUTOREFRESH_CONFIG 0x2B4u      /* bit31 使能，[15:0] 每几个 TE 传一帧 */
#define SM8750_MDP_INTF1_INTR_EN        0x351C0u        /* = 0xAE361C0 */
#define SM8750_MDP_INTF1_TEAR_INTR_EN   0x35800u        /* = 0xAE36800 */
#define SM8750_MDP_INTF1_TEAR_INTR_STATUS 0x35804u
#define SM8750_MDP_INTF1_TEAR_INTR_CLEAR 0x35808u
#define SM8750_TEAR_INTR_RD_PTR         (1u << 2)
#define SM8750_DSI0_PHYS                0x0AE94000ull
#define SM8750_DSI_INT_CTRL             0x110u          /* 状态 W1C + 使能位 */
#define PKX110_PANEL_WIDTH              1216u
#define PKX110_PANEL_HEIGHT             2640u
#define PKX110_PANEL_STRIDE             (PKX110_PANEL_WIDTH * 4u)          /* 4864；以 PE_Video.v_rowBytes 为准 */
#define PKX110_PANEL_FRAME_BYTES        (PKX110_PANEL_STRIDE * PKX110_PANEL_HEIGHT)   /* 0xC3F000 */
#define PKX110_PANEL_TRANSFER_US_120    6800u           /* qcom,mdss-mdp-transfer-time-us */
#define PKX110_SPLASH_PHYS              0xFC800000ull   /* GOP 帧缓冲 */
#define PKX110_SPLASH_BYTES             0x02B00000u     /* splash_region，可放 3 帧 */
#define PKX110_SCANOUT_BUF(k)           (PKX110_SPLASH_PHYS + (uint64_t)(k) * PKX110_PANEL_FRAME_BYTES)   /* k = 0,1,2 */

/* ===================================================================================================================
 * 20. 编译期断言：设计（ARCHITECTURE/IMPLEMENTATION_PLAN）点名的取值，以及合成值与位字段的一致性
 * =================================================================================================================== */
/* 任务与设计点名的偏移 */
A830_STATIC_ASSERT(A8XX_CP_SQE_CNTL == 0x815u, "Gen8 CP_SQE_CNTL is 0x815 (ARCH 2.2, 4.9)");
A830_STATIC_ASSERT(A8XX_CP_RB_RPTR_ADDR_BV == 0x808u, "0x808 is CP_RB_RPTR_ADDR_BV on Gen8, never SQE_CNTL");
A830_STATIC_ASSERT(A8XX_CP_SCRATCH_GLOBAL(2) == 0x82Cu, "fence scratch CP_SCRATCH_GLOBAL[2] (ARCH 4.10)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_0_STATUS == 0x6Au, "RBBM_INT_0_STATUS (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_CLEAR_CMD == 0x61u, "RBBM_INT_CLEAR_CMD (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_RBBM_INT_0_MASK == 0x62u, "RBBM_INT_0_MASK (ARCH 4.12.3)");
A830_STATIC_ASSERT(A8XX_GMUCX_AO_COUNTER_LO == 0x1F840u && A8XX_GMUCX_AO_COUNTER_HI == 0x1F841u, "GMU AO counter (ARCH 1.3 #5)");
A830_STATIC_ASSERT(A8XX_GMUCX_CM3_SYSRESET == 0x1F800u, "CM3_SYSRESET (ARCH 0.3)");
A830_STATIC_ASSERT(A8XX_RBBM_PERFCTR_SRAM_INIT_CMD == 0x449u && A8XX_RBBM_SLICE_PERFCTR_SRAM_INIT_CMD == 0x5E8u &&
                   A8XX_RBBM_PERFCTR_SRAM_INIT_STATUS == 0x19Fu, "SRAM init registers (ARCH 2.2, 4.10)");
A830_STATIC_ASSERT(A8XX_CP_SQE_INSTR_BASE == 0x816u && A8XX_CP_AQE_INSTR_BASE_0 == 0x818u && A8XX_CP_AQE_INSTR_BASE_1 == 0x81Au,
                   "microcode bases (ARCH 4.9)");
A830_STATIC_ASSERT(A8XX_CP_RB_BASE == 0x800u && A8XX_CP_RB_CNTL == 0x802u && A8XX_CP_RB_RPTR_ADDR == 0x804u &&
                   A8XX_CP_RB_RPTR == 0x806u && A8XX_CP_RB_WPTR == 0x807u, "ring registers (ARCH 4.9)");
A830_STATIC_ASSERT(A8XX_CP_APERTURE_CNTL_HOST == 0x81Cu && A8XX_RBBM_GBIF_HALT == 0x0Au && A8XX_GBIF_HALT == 0x3C45u,
                   "first GX writes of hw_init (ARCH 4.7.8, 4.8 step 1)");
A830_STATIC_ASSERT(A8XX_CP_SMMU_STREAM_ID_LPAC == 0x814u && A830_CP_SMMU_STREAM_ID_LPAC_VALUE == 0x101u, "LPAC stream (ARCH 4.5.5)");
A830_STATIC_ASSERT(A8XX_RB_GC_GMEM_PROTECT == 0x8E09u && A8XX_RBBM_SECVID_TRUST_CNTL == 0xF400u, "ARCH 4.11");
A830_STATIC_ASSERT(A8XX_CP_PROTECT_GLOBAL(63) == 0x88Fu && A8XX_CP_PROTECT_PIPE(15) == 0x8AFu, "protect slots (ARCH 4.8 step 13)");
A830_STATIC_ASSERT(A8XX_TPL1_BICUBIC_WEIGHTS_TABLE(0) == 0xB606u && A8XX_CP_PERFCTR_CP_SEL(0) == 0x8D0u, "ARCH 4.8 steps 6, 8");
A830_STATIC_ASSERT(A8XX_GMUAO_AHB_FENCE_STATUS == 0x23B13u && A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW == 0x23B15u,
                   "ARCH 4.9, 4.13.2");
A830_STATIC_ASSERT(A8XX_GMUCX_POWER_COUNTER_ENABLE == 0x1FC10u && A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0 == 0x1FCA0u, "ARCH 4.16");
A830_STATIC_ASSERT(A8XX_GMU_DTCM_CORE_FW_VERSION == 0x1D3F8u, "Mesa GMU_CORE_FW_VERSION");

/* 窗口与换算（ARCH 0.3） */
A830_STATIC_ASSERT(A830_GMU_PHYS - A830_GPU_PHYS == A830_GMU_WIN_DELTA, "GMU window delta");
A830_STATIC_ASSERT(A830_CX_MISC_PHYS - A830_GPU_PHYS == A830_CX_MISC_WIN_DELTA, "CX_MISC window delta");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUCX_CM3_SYSRESET) == 0x47000u, "CM3_SYSRESET at gmu window +0x47000");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUCX_AO_COUNTER_LO) == 0x47100u &&
                   A830_GMU_REG_BYTE(A8XX_GMUCX_AO_COUNTER_HI) == 0x47104u, "AO counter at gmu window +0x47100/+0x47104");
A830_STATIC_ASSERT(A830_GMU_REG_BYTE(A8XX_GMUAO_AHB_FENCE_STATUS) == 0x57C4Cu, "AHB fence status at gmu window +0x57C4C");
A830_STATIC_ASSERT(A830_GMU_REG_IN_WINDOW(A8XX_GMU_CM3_ITCM_START) && A830_GMU_REG_IN_WINDOW(A8XX_GMUAO_RBBM_INT_UNMASKED_STATUS_SHADOW),
                   "GMU registers inside the gmu window");
A830_STATIC_ASSERT(A830_CX_MISC_REG_IN_WINDOW(A8XX_CX_MISC_CX_AHB_AON_CNTL) && A830_CX_MISC_REG_IN_WINDOW(A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS),
                   "CX_MISC registers inside the cx_misc window");
A830_STATIC_ASSERT(A830_GPU_REG_IN_WINDOW(A8XX_RBBM_SECVID_TSB_CNTL) && A830_GPU_REG_IN_WINDOW(A8XX_GBIF_HALT_ACK), "GPU window");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_RBBM_INT_0_STATUS) == 0x03D001A8ull && A830_GPU_REG_PHYS(A8XX_RBBM_INT_CLEAR_CMD) == 0x03D00184ull &&
                   A830_GPU_REG_PHYS(A8XX_RBBM_INT_0_MASK) == 0x03D00188ull, "RBBM interrupt registers (perf input)");
/* B1–B8、OOB、强制关断里出现的物理地址（ARCH 4.7.3、4.7.8、4.7.9） */
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_SYSRESET) == 0x03D7E000ull, "B1");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_CLR) == 0x03D7E644ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_CLR) == 0x03D8EC10ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_MASK) == 0x03D7E64Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_MASK) == 0x03D8EC18ull, "B2");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUAO_RSCC_CONTROL_REQ) == 0x03D8EC1Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_RSCC_CONTROL_ACK) == 0x03D8EC20ull &&
                   A830_RSCC_REG_PHYS(A8XX_RSCC_SEQ_BUSY_DRV0) == 0x03D50404ull, "B3");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMU_CM3_ITCM_START) == 0x03D6D000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMU_CM3_DTCM_START) == 0x03D71000ull, "B4");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMU_DTCM_CORE_FW_VERSION) == 0x03D74FE0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMU_DTCM_HFI_VERSION) == 0x03D74FF0ull, "B5");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_RPMH_POWER_STATE) == 0x03D7DFA4ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CX_FALNEXT_INTF) == 0x03D7DFB4ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CX_FAL_INTF) == 0x03D7DFB0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_FW_INIT_RESULT) == 0x03D7E070ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_BOOT_CONFIG) == 0x03D7E004ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_QTBL_ADDR) == 0x03D7E614ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_QTBL_INFO) == 0x03D7E610ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_RANGE_0) == 0x03D8EC44ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_CM3_CFG) == 0x03D7E0B4ull, "B6 (1)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GBIF_QSB_SIDE0) == 0x03D0F00Cull && A830_GPU_REG_PHYS(A8XX_GBIF_QSB_SIDE3) == 0x03D0F018ull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_CX_CONFIG) == 0x03D0F000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_MRC_GBIF_QOS_CTRL) == 0x03D7D42Cull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_HALT) == 0x03D0F114ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_9) == 0x03D7E724ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_10) == 0x03D7E728ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GENERAL_8) == 0x03D7E720ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_SYS_BUS_CONFIG) == 0x03D7D03Cull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_ICACHE_CONFIG) == 0x03D7D000ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_DCACHE_CONFIG) == 0x03D7D004ull, "B6 (2)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_GMU2HOST_INTR_INFO) == 0x03D7E648ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AO_HOST_INTERRUPT_STATUS) == 0x03D8EC14ull, "B7");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_CTRL_INIT) == 0x03D7E618ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_HFI_CTRL_STATUS) == 0x03D7E600ull, "B8");
A830_STATIC_ASSERT(A830_RSCC_REG_PHYS(A8XX_RSCC_RSC_STATUS0_DRV0) == 0x03D50010ull, "RSCC sleep (ARCH 4.7.4)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_HOST2GMU_INTR_SET) == 0x03D7E650ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_GFX_PWR_CLK_STATUS) == 0x03D7DFA0ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_GPU_CX_BUSY_MASK) == 0x03D8EC38ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_0) == 0x03D7F100ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_SELECT_XOCLK_1) == 0x03D7F104ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_ENABLE) == 0x03D7F040ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_MODE_CNTL) == 0x03D8EC24ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_DELAY_CNTL) == 0x03D8EC28ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_CGC_HYST_CNTL) == 0x03D8EC2Cull, "OOB and GX confirmation (ARCH 4.7.8)");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUCX_PWR_COL_KEEPALIVE) == 0x03D7DF90ull &&
                   A830_RSCC_REG_PHYS(A8XX_RSCC_TCS_DRV0_STATUS(0)) == 0x03D50D28ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_STATUS_CLR) == 0x03D8EC50ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_CTRL) == 0x03D8EC40ull &&
                   A830_GPU_REG_PHYS(A8XX_GBIF_HALT_ACK) == 0x03D0F118ull, "force off (ARCH 4.7.9)");
A830_STATIC_ASSERT(A8XX_RSCC_TCS_DRV0_STATUS(9) == 0x932u, "KGSL GEN8_RSCC_TCS9_DRV0_STATUS");
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_GMUAO_GPU_CX_BUSY_STATUS) == 0x03D8EC30ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_XOCLK_L_0) == 0x03D7F280ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUCX_POWER_COUNTER_XOCLK_H_0) == 0x03D7F284ull &&
                   A830_GPU_REG_PHYS(A8XX_GMUAO_AHB_FENCE_STATUS) == 0x03D8EC4Cull, "ARCH 4.9, 4.16");
/* CX_MISC（ARCH 4.4.2、4.7.8） */
A830_STATIC_ASSERT(A830_GPU_REG_PHYS(A8XX_CX_MISC_SW_FUSE_VALUE) == 0x03D9F000ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_SW_FUSE_FREQ_LIMIT_STATUS) == 0x03D9F014ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_TCM_RET_CNTL) == 0x03D9E0E4ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_AO_COUNTER_LO) == 0x03D9E200ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_AO_COUNTER_HI) == 0x03D9E204ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_CX_AHB_AON_CNTL) == 0x03D9E040ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_CX_AHB_HOST_CNTL) == 0x03D9E050ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_INT_CLEAR_CMD) == 0x03D9E0C4ull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_INT_0_MASK) == 0x03D9E0CCull &&
                   A830_GPU_REG_PHYS(A8XX_CX_MISC_GFX_PWR_CLK_STATUS) == 0x03D9E20Cull, "CX_MISC physical addresses");
A830_STATIC_ASSERT(A830_CX_MISC_REG_BYTE(A8XX_CX_MISC_SW_FUSE_VALUE) == 0x1000u &&
                   A830_CX_MISC_REG_BYTE(A8XX_CX_MISC_TCM_RET_CNTL) == 0x0E4u, "Linux cx_mem offsets 0x400 and 0x39");
A830_STATIC_ASSERT(A830_GX_CFG_GDSCR_PHYS == A830_GX_GDSCR_PHYS + 4u, "GX CFG_GDSCR = GDSCR + 4 (ARCH 4.7.9 step 6)");
/* SMMU 地址（ARCH 4.5.2） */
A830_STATIC_ASSERT(A830_SMMU_PHYS + A830_SMMU_GR1 == 0x03DA1000ull && A830_SMMU_PHYS + A830_SMMU_GR0_SMR(0) == 0x03DA0800ull &&
                   A830_SMMU_PHYS + A830_SMMU_GR0_S2CR(0) == 0x03DA0C00ull, "SMMU global addresses");
A830_STATIC_ASSERT(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750) == 32u &&
                   A830_SMMU_PHYS + A830_SMMU_CB_OFF(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750), 0) == 0x03DC0000ull &&
                   A830_SMMU_PHYS + A830_SMMU_CB_OFF(A830_SMMU_GLOBAL_PAGES(A830_SMMU_IDR1_SM8750), 2) == 0x03DC2000ull,
                   "CB0 0x3DC0000, CB2 0x3DC2000");
A830_STATIC_ASSERT(A830_SMMU_IDR1_NUMCB(A830_SMMU_IDR1_SM8750) == 21u && A830_SMMU_IDR0_NUMSMRG(A830_SMMU_IDR0_SM8750) == 24u &&
                   (A830_SMMU_IDR0_SM8750 & (A830_SMMU_IDR0_S1TS | A830_SMMU_IDR0_SMS | A830_SMMU_IDR0_CTTW)) ==
                   (A830_SMMU_IDR0_S1TS | A830_SMMU_IDR0_SMS | A830_SMMU_IDR0_CTTW) &&
                   A830_SMMU_OAS_BITS(A830_SMMU_IDR2_OAS(A830_SMMU_IDR2_SM8750)) == 36u &&
                   A830_SMMU_OAS_BITS(A830_SMMU_IDR2_UBS(A830_SMMU_IDR2_SM8750)) == 48u &&
                   (A830_SMMU_IDR2_SM8750 & A830_SMMU_IDR2_PTFS_4K) != 0u &&
                   (A830_SMMU_IDR1_SM8750 & A830_SMMU_IDR1_PAGESIZE_64K) == 0u, "SM8750 SMMU ID registers (ARCH 4.5.1)");
/* SMMU 取值（ARCH 4.5.4） */
A830_STATIC_ASSERT(A830_SMMU_S2CR_FAULT_NSH == ((A830_SMMU_S2CR_TYPE_FAULT << 16) | A830_SMMU_S2CR_SHCFG_NSH), "S2CR fault");
A830_STATIC_ASSERT(A830_SMMU_S2CR_TRANS_NSH(2) == 0x302u && A830_SMMU_S2CR_TRANS_NSH(0) == 0x300u, "S2CR routes read back 0x302/0x300");
A830_STATIC_ASSERT(A830_SMMU_S2CR_TYPE(A830_SMMU_S2CR_BOOT_SM8750) == A830_SMMU_S2CR_TYPE_TRANS &&
                   A830_SMMU_S2CR_CBNDX(A830_SMMU_S2CR_BOOT_SM8750) == 24u &&
                   A830_SMMU_S2CR_PRIVCFG(A830_SMMU_S2CR_BOOT_SM8750) == 3u, "boot S2CR translate->CB24, PRIVCFG 3");
A830_STATIC_ASSERT(A830_SMMU_SMR(A830_SID_GMU, 0) == 0x80000005u && A830_SMMU_SMR(A830_SID_LPAC, 0) == 0x80000001u &&
                   A830_SMMU_SMR_COVERS(0x80000005u, 5u) && !A830_SMMU_SMR_COVERS(0x80000005u, 1u) &&
                   A830_SMMU_SMR_COVERS(A830_SMMU_SMR(0, 7), 5u) && !A830_SMMU_SMR_COVERS(0x00000005u, 5u), "SMR encoding and match");
A830_STATIC_ASSERT(A830_SMMU_CBAR_VALUE == (A830_SMMU_CBAR_TYPE_S1_TRANS_S2_BYPASS | A830_SMMU_CBAR_S1_MEMATTR_WB |
                                            A830_SMMU_CBAR_S1_BPSHCFG_NSH), "CBAR 0x1F300");
A830_STATIC_ASSERT(A830_SMMU_SCTLR_ENABLE == (A830_SMMU_SCTLR_M | A830_SMMU_SCTLR_TRE | A830_SMMU_SCTLR_AFE | A830_SMMU_SCTLR_CFRE |
                                              A830_SMMU_SCTLR_CFIE | A830_SMMU_SCTLR_HUPCF | A830_SMMU_SCTLR_ASIDPNE) &&
                   A830_SMMU_SCTLR_READBACK == (A830_SMMU_SCTLR_ENABLE & ~A830_SMMU_SCTLR_ASIDPNE), "SCTLR 0x1167, reads 0x167");
A830_STATIC_ASSERT(A830_SMMU_TCR2_VALUE == (A830_SMMU_TCR2_SEP_UPSTREAM | A830_SMMU_TCR2_AS | A830_SMMU_TCR2_PASIZE_36) &&
                   (A830_SMMU_TCR2_VALUE | A830_SMMU_TCR2_TBI0 | A830_SMMU_TCR2_TBI1) == 0x00038071u, "TCR2 0x38011, reads 0x38071");
A830_STATIC_ASSERT(A830_SMMU_TCR_CB0_VALUE == (A830_SMMU_TCR_T0SZ(32) | A830_SMMU_TCR_IRGN0(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN0(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH0(A830_SMMU_SH_IS) | A830_SMMU_TCR_TG0_4K |
                   A830_SMMU_TCR_T1SZ(32) | A830_SMMU_TCR_EPD1 | A830_SMMU_TCR_IRGN1(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN1(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH1(A830_SMMU_SH_IS) | A830_SMMU_TCR_TG1_4K),
                   "CB0 TCR 0xB5A03520");
A830_STATIC_ASSERT(A830_SMMU_TCR_CB2_VALUE == (A830_SMMU_TCR_T0SZ(32) | A830_SMMU_TCR_IRGN0(A830_SMMU_RGN_WBWA) |
                   A830_SMMU_TCR_ORGN0(A830_SMMU_RGN_WBWA) | A830_SMMU_TCR_SH0(A830_SMMU_SH_IS) | A830_SMMU_TCR_EPD1 |
                   A830_SMMU_TCR_TG1_4K), "CB2 TCR 0x80803520");
A830_STATIC_ASSERT(A830_SMMU_FSR_FAULT_MASK == (A830_SMMU_FSR_MULTI | A830_SMMU_FSR_SS | A830_SMMU_FSR_UUT | A830_SMMU_FSR_ASF |
                   A830_SMMU_FSR_TLBLKF | A830_SMMU_FSR_TLBMCF | A830_SMMU_FSR_EF | A830_SMMU_FSR_PF | A830_SMMU_FSR_AFF |
                   A830_SMMU_FSR_TF) && (0x400u & A830_SMMU_FSR_FAULT_MASK) == 0u, "FSR fault mask 0xC00001FE; 0x400 is format");
A830_STATIC_ASSERT(A830_SMMU_TTBR(A830_SMMU_ASID(A830_SMMU_CB_GPU), 0x987654000ull) == 0x0001000987654000ull &&
                   A830_SMMU_ASID(A830_SMMU_CB_GMU) == 3u, "TTBR = ASID<<48 | root; GPU ASID 1, GMU ASID 3");
A830_STATIC_ASSERT(A830_SMMU_TLBIVA_VALUE(0x20001000ull, 1u) == 0x0001000000020001ull, "TLBIVAL value = iova>>12 | ASID<<48");
A830_STATIC_ASSERT(A830_SMMU_APERTURE_ARG(0) == 0xFFFF0000u, "CP_SMMU_APERTURE x2 for CB0 (ARCH 4.4.1)");
/* PTE（ARCH 4.6.3） */
A830_STATIC_ASSERT(A830_PTE_USER_RW_NC == (A830_PTE_PAGE | A830_PTE_ATTRINDX(A830_SMMU_MAIR_IDX_NC) | A830_PTE_AP_EL0 | A830_PTE_SH_OUTER |
                   A830_PTE_AF | A830_PTE_NG | A830_PTE_PXN | A830_PTE_XN), "user RW NC");
A830_STATIC_ASSERT(A830_PTE_USER_RO_NC == (A830_PTE_USER_RW_NC | A830_PTE_AP_RDONLY), "user RO NC");
A830_STATIC_ASSERT(A830_PTE_KERNEL_RW_NC == (A830_PTE_USER_RW_NC & ~A830_PTE_AP_EL0) &&
                   A830_PTE_KERNEL_RO_NC == (A830_PTE_KERNEL_RW_NC | A830_PTE_AP_RDONLY), "kernel privileged NC");
A830_STATIC_ASSERT(A830_PTE_UCODE == (A830_PTE_USER_RO_NC & ~(A830_PTE_PXN | A830_PTE_XN)), "microcode: executable");
A830_STATIC_ASSERT(A830_PTE_COHERENT_RW == (A830_PTE_PAGE | A830_PTE_ATTRINDX(A830_SMMU_MAIR_IDX_WB) | A830_PTE_AP_EL0 |
                   A830_PTE_SH_INNER | A830_PTE_AF | A830_PTE_NG | A830_PTE_PXN | A830_PTE_XN) &&
                   A830_PTE_COHERENT_RO == (A830_PTE_COHERENT_RW | A830_PTE_AP_RDONLY), "coherent WB+IS");
/* 中断与 CP 取值（ARCH 4.8、4.12） */
A830_STATIC_ASSERT(A8XX_INT_MASK == (A8XX_RBBM_INT_0_CP_AHB_ERROR | A8XX_RBBM_INT_0_ATB_ASYNCFIFO_OVERFLOW | A8XX_RBBM_INT_0_GPC_ERROR |
                   A8XX_RBBM_INT_0_CP_SW | A8XX_RBBM_INT_0_CP_HW_ERROR | A8XX_RBBM_INT_0_PM4CPINTERRUPT |
                   A8XX_RBBM_INT_0_CP_RB_DONE_TS | A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS | A8XX_RBBM_INT_0_ATB_BUS_OVERFLOW |
                   A8XX_RBBM_INT_0_HANG_DETECT | A8XX_RBBM_INT_0_UCHE_OOB_ACCESS | A8XX_RBBM_INT_0_UCHE_TRAP |
                   A8XX_RBBM_INT_0_TSB_WRITE_ERROR | A8XX_RBBM_INT_0_SW_FUSE_VIOLATION), "A8XX_INT_MASK 0x33D283C2");
A830_STATIC_ASSERT(A8XX_INT_ERRORS == (A8XX_INT_MASK & ~(A8XX_RBBM_INT_0_PM4CPINTERRUPT | A8XX_RBBM_INT_0_CP_RB_DONE_TS |
                   A8XX_RBBM_INT_0_CP_CACHE_FLUSH_TS)), "error bits = mask minus normal events and the fence");
A830_STATIC_ASSERT(A830_INT_MASK_FENCE_ONLY == 0x00100000u && (A8XX_INT_FATAL & A8XX_INT_ERRORS) == A8XX_INT_FATAL, "ARCH 4.12.3");
A830_STATIC_ASSERT(A8XX_CP_GLOBAL_INT_HWFAULT(A8XX_PIPE_BR) == (1u << 0) && A8XX_CP_GLOBAL_INT_HWFAULT(A8XX_PIPE_DDE_BV) == (1u << 6) &&
                   A8XX_CP_GLOBAL_INT_SWFAULT(A8XX_PIPE_BR) == (1u << 16) && A8XX_CP_GLOBAL_INT_SWFAULT(A8XX_PIPE_DDE_BV) == (1u << 22) &&
                   A830_CP_INTERRUPT_STATUS_MASK_GLOBAL_VALUE == (0x7Fu | (0x7Fu << 16)), "HW and SW fault bits of BR..DDE_BV");
A830_STATIC_ASSERT(A830_CP_INTERRUPT_STATUS_MASK_PIPE_VALUE == (0x7Fu | (0x3Fu << 8) | (1u << 19) | (0x3Fu << 21)),
                   "pipe interrupt mask 0x07E83F7F");
A830_STATIC_ASSERT(A830_CP_HW_FAULT_STATUS_MASK_PIPE_VALUE == (0x7Fu | (7u << 8)), "pipe HW fault mask 0x77F");
A830_STATIC_ASSERT(A830_CP_APRIV_VALUE == (A8XX_CP_APRIV_ICACHE | A8XX_CP_APRIV_RBFETCH | A8XX_CP_APRIV_RBPRIVLEVEL |
                   A8XX_CP_APRIV_RBRPWB) && A830_CP_APRIV_BR_VALUE == (A830_CP_APRIV_VALUE | A8XX_CP_APRIV_CDREAD |
                   A8XX_CP_APRIV_CDWRITE), "APRIV BR 0x6F, others 0x0F (ARCH 4.6.2, 4.8 step 15)");
A830_STATIC_ASSERT(A830_CP_PROTECT_CNTL_VALUE == (A8XX_CP_PROTECT_CNTL_ACCESS_PROT_EN | A8XX_CP_PROTECT_CNTL_ACCESS_FAULT_ON_VIOL_EN |
                   A8XX_CP_PROTECT_CNTL_LAST_SPAN_INF_RANGE | A8XX_CP_PROTECT_CNTL_HALT_SQE_RANGE), "CP_PROTECT_CNTL 0xFFFF000B");
A830_STATIC_ASSERT(A8XX_CP_PROTECT_REG(0x27C02u, 0u, 1) == A830_CP_PROTECT_LAST_VALUE, "last protect entry 0x80027C02");
A830_STATIC_ASSERT(A8XX_CP_APERTURE_CNTL_HOST_PIPE(A8XX_PIPE_BR) == 0x1000u && A8XX_CP_APERTURE_CNTL_HOST_PIPE(A8XX_PIPE_DDE_BV) == 0x7000u,
                   "aperture = pipe << 12 (ARCH 4.8)");
A830_STATIC_ASSERT(A830_CP_RB_CNTL_VALUE == (A8XX_CP_RB_CNTL_BUFSZ(12) | A8XX_CP_RB_CNTL_BLKSZ(2)) &&
                   (1u << 12) * 8u == A830_RING_BYTES && (1u << 2) * 8u == A830_RING_BLOCK_BYTES, "CP_RB_CNTL 0x20C for 32 KiB");
A830_STATIC_ASSERT(A830_CP_ME_INIT_FEATURES == (A830_CP_ME_INIT_MULTI_CONTEXT | A830_CP_ME_INIT_ERROR_DETECTION |
                   A830_CP_ME_INIT_DEFAULT_RESET | A830_CP_ME_INIT_NO_PERFCTR_SAVE | A830_CP_ME_INIT_PWRUP_LIST) &&
                   A830_CP_THREAD_CONTROL_INIT == 0x08000000u && A830_CP_INIT_RING_DWORDS == 2u + 1u + A830_CP_ME_INIT_DWORDS,
                   "CP_ME_INIT payload (ARCH 4.9)");
A830_STATIC_ASSERT(A830_FENCE_EVENT == (A8XX_EVENT_CACHE_CLEAN | A8XX_CP_EVENT_WRITE7_WRITE_ENABLED) &&
                   A830_FENCE_EVENT_IRQ == (A830_FENCE_EVENT | A8XX_CP_EVENT_WRITE7_IRQ), "fence events (ARCH 4.10)");
A830_STATIC_ASSERT(A830_RBBM_INTERFACE_HANG_INT_CNTL_VALUE == (A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN | A830_HANG_DETECT_CYCLES) &&
                   A830_RBBM_SLICE_INTERFACE_HANG_INT_CNTL_VALUE == A8XX_RBBM_INTERFACE_HANG_INT_CNTL_EN, "hang detect (ARCH 4.8 step 11)");
/* UCHE/UBWC/GBIF（ARCH 4.8、4.14、4.15） */
A830_STATIC_ASSERT(A830_GMEM_BASE == 0x4000000ull && A830_GMEM_BASE % 0x4000000ull == 0u &&
                   A830_GMEM_BASE + A830_GMEM_BYTES <= A830_GPU_VA_CLIENT_BASE, "GMEM window 0x4000000, 12 MiB");
A830_STATIC_ASSERT(A830_UCHE_CLIENT_PF_VALUE == ((1u << 7) | 1u), "UCHE_CLIENT_PF 0x81");
A830_STATIC_ASSERT(A830_UBWC_HBB == 3u && A830_GRAS_NC_MODE_CNTL_VALUE == (A830_UBWC_HBB << 5) &&
                   A830_RB_CCU_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 3) | (A830_UBWC_HBB_LO << 1)) &&
                   A830_RB_CMP_NC_MODE_CNTL_VALUE == ((A830_UBWC_MODE_TAG << 15) | (A830_UBWC_RGB565_PREDICATOR << 2) |
                                                      (A830_UBWC_AMSBC << 1)) &&
                   A830_SP_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 10) | (A830_UBWC_UAVFLAGPRD_INV << 4) | (A830_UBWC_HBB_LO << 1)) &&
                   A830_TPL1_NC_MODE_CNTL_VALUE == ((A830_UBWC_HBB_HI << 4) | (A830_UBWC_HBB_LO << 1)), "UBWC NC_MODE values (ARCH 4.8 step 7)");
A830_STATIC_ASSERT(A8XX_GBIF_SCACHE_CNTL1_SCID(SM8750_LLCC_SCID_GPU) == A830_GBIF_SCACHE_CNTL1_SCID9 &&
                   A8XX_GBIF_SCACHE_CNTL0_SCID(SM8750_LLCC_SCID_GPU) == A830_GBIF_SCACHE_CNTL0_SCID9, "GBIF_SCACHE for SCID 9 (ARCH 4.8 step 9a)");
A830_STATIC_ASSERT(SM8750_LLCC_ATTR3_MAX_CAP(SM8750_LLCC_GPU_MAX_CAP_KIB, 4u) == SM8750_LLCC_ATTR3_GPU_VALUE &&
                   SM8750_LLCC_ATTR3_MAX_CAP(SM8750_LLCC_GPUHTW_MAX_CAP_KIB, 4u) == SM8750_LLCC_ATTR3_GPUHTW_VALUE &&
                   SM8750_LLCC_ATTR2_GPU_VALUE == (SM8750_LLCC_ATTR2_FIXED_SIZE | SM8750_LLCC_ATTR2_PRIORITY(1)) &&
                   SM8750_LLCC_BCAST_OR_PHYS + SM8750_LLCC_V6_ATTR0(SM8750_LLCC_SCID_GPU) == 0x26841240ull,
                   "LLCC slice attributes (ARCH 4.15)");
/* GMU 取值（ARCH 4.7） */
A830_STATIC_ASSERT(A830_GMU2HOST_IRQ_CLEAR == (A830_GMU2HOST_SIDEMSGQ | A830_GMU2HOST_DBGQ | A830_GMU2HOST_CM3_FAULT |
                   A830_GMU2HOST_CM3_FAULT_LINUX) && A830_GMU2HOST_MASK_RUN == (uint32_t)~A830_GMU2HOST_IRQ_CLEAR,
                   "GMU2HOST mask 0xFF7F7FF9 opens exactly the bits 336 clears (ARCH 4.7.3 B2, 4.12.3)");
A830_STATIC_ASSERT((A830_GMU2HOST_IRQ_CLEAR & A830_GMU2HOST_OOB_MASK) == A830_GMU2HOST_CM3_FAULT_LINUX &&
                   (A830_GMU2HOST_IRQ_CLEAR & A830_OOB_GPU_ACK) == 0u, "336 never clears the OOB ack bit31");
A830_STATIC_ASSERT(A830_GMU_AO_MASK_RUN == (uint32_t)~(A830_GMU_AO_WDOG_BITE | A830_GMU_AO_FENCE_ERR | A830_GMU_AO_HOST_AHB_BUS_ERR),
                   "AO mask 0xFFFFFFD6");
A830_STATIC_ASSERT(A830_OOB_SET(A830_OOB_REQ_GPU) == A830_OOB_GPU_SET && A830_OOB_ACK(A830_OOB_REQ_GPU) == A830_OOB_GPU_ACK &&
                   A830_OOB_CLEAR(A830_OOB_REQ_GPU) == A830_OOB_GPU_CLEAR && A830_OOB_SET(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_SET &&
                   A830_OOB_ACK(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_ACK &&
                   A830_OOB_CLEAR(A830_OOB_REQ_PERFCNTR) == A830_OOB_PERFCNTR_CLEAR, "OOB bits (ARCH 4.7.8)");
A830_STATIC_ASSERT(A830_AHB_FENCE_RANGE(0x8A0u) == A830_AHB_FENCE_RANGE_KGSL && A830_AHB_FENCE_RANGE(0x8C0u) == A830_AHB_FENCE_RANGE_LINUX,
                   "AHB fence range (ARCH 1.3 #12)");
A830_STATIC_ASSERT(A830_GMU_LOG_CFG(A830_GMU_VA_LOG, A830_GMU_LOG_BYTES) == 0x60004003u, "GENERAL_8 = 0x60004003 (ARCH 4.7.2)");
A830_STATIC_ASSERT(A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_OFF == (A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_GDSC_OFF |
                   A8XX_GMUCX_GFX_PWR_CLK_STATUS_GX_CLK_OFF), "GX on = [1:0] == 0");
A830_STATIC_ASSERT((A830_GMU_FW_INIT_READY & ~A830_GMU_FW_INIT_MASK) == 0u && (A830_GMU_FW_INIT_NMI_MASK & A830_GMU_FW_INIT_MASK) == 0u &&
                   (A830_GMU_CM3_CFG_VALUE & A830_GMU_CM3_CFG_NMI) == 0u, "init result fields; CM3_CFG NMI bit clear");
A830_STATIC_ASSERT(A830_GMU_VER_MAJOR(A830_GMU_HFI_VERSION) == 2u && A830_GMU_VER_MINOR(A830_GMU_HFI_VERSION) == 7u &&
                   A830_GMU_VER_STEP(A830_GMU_HFI_VERSION) == 1u && A830_GMU_VER_MINOR(A830_GMU_CORE_FW_VERSION) == 1u &&
                   A830_GMU_VER_STEP(A830_GMU_CORE_FW_VERSION) == 25u && A830_GMU_CORE_FW_VERSION > A830_GMU_CORE_NEW_INIT_AFTER &&
                   A830_GMU_HFI_VERSION >= A830_GMU_HFI_TABLE_FORMAT_MIN &&
                   A830_GMU_VER_MINOR(A830_GMU_HFI_VERSION) > A830_GMU_HFI_V5_MINOR_ABOVE, "firmware versions (ARCH 4.7.3 B5)");
A830_STATIC_ASSERT(A830_GMU_VA_ITCM + A830_GMU_ITCM_BYTES == 0x4000u && A830_GMU_VA_DTCM + A830_GMU_DTCM_BYTES == 0x10008000u &&
                   A830_GMU_ITCM_BYTES == A8XX_GMU_TCM_DWORDS * 4u && A8XX_GMU_CM3_DTCM_START - A8XX_GMU_CM3_ITCM_START == A8XX_GMU_TCM_DWORDS &&
                   A830_GMU_VA_PERSIST + A830_GMU_PERSIST_BYTES == A830_GMU_VA_LOG &&
                   A830_GMU_VA_LOG + A830_GMU_LOG_BYTES == A830_GMU_VA_HFI, "GMU VA layout (ARCH 4.7.2)");
/* HFI（ARCH 4.7.5–4.7.6） */
A830_STATIC_ASSERT(A830_HFI_PERF_TABLE_DWORDS(12u, 3u) == 49u &&
                   A830_HFI_HDR(A830_HFI_H2F_TABLE, A830_HFI_MSG_CMD, 49u, 1u) == 0x0010310Fu, "M1 header 0x0010310F");
A830_STATIC_ASSERT(A830_HFI_BW_TABLE_DWORDS == 1u + 5u + A830_HFI_BW_MAX_CNOC_CMDS + A830_HFI_BW_MAX_CNOC_LEVELS * A830_HFI_BW_MAX_CNOC_CMDS +
                   A830_HFI_BW_MAX_DDR_CMDS + A830_HFI_BW_MAX_LEVELS * A830_HFI_BW_MAX_DDR_CMDS &&
                   A830_HFI_HDR(A830_HFI_H2F_BW_VOTE_TBL, A830_HFI_MSG_CMD, A830_HFI_BW_TABLE_DWORDS, 2u) == 0x0020A003u,
                   "M2 header 0x0020A003");
A830_STATIC_ASSERT((A830_HFI_HDR(A830_HFI_H2F_FEATURE_CTRL, 0u, A830_HFI_FEATURE_CTRL_DWORDS, 0u) == 0x40Bu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_CORE_FW_START, 0u, A830_HFI_CORE_FW_START_DWORDS, 0u) == 0x20Eu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_GET_VALUE, 0u, A830_HFI_GET_VALUE_DWORDS, 0u) == 0x30Cu) &&
                   (A830_HFI_HDR(A830_HFI_H2F_START, 0u, A830_HFI_START_DWORDS, 0u) == 0x10Au) &&
                   (A830_HFI_HDR(A830_HFI_H2F_GX_BW_PERF_VOTE, 0u, A830_HFI_GX_BW_PERF_VOTE_DWORDS, 0u) == 0x41Eu),
                   "M5/M6/M7/M8/M9 headers");
A830_STATIC_ASSERT(A830_HFI_ACD_TABLE_DWORDS == 5u + 32u && A830_HFI_ACD_ENABLE_BY_LEVEL == (((1u << 12) - 1u) & ~((1u << 4) - 1u)),
                   "ACD table 37 dwords, levels 4..11");
A830_STATIC_ASSERT(A830_HFI_QTBL_SIZE_BYTES == (A830_HFI_QTBL_HDR_DWORDS + A830_HFI_QUEUE_COUNT * A830_HFI_QHDR_DWORDS) * 4u &&
                   A830_HFI_QUEUE_TYPE(A830_HFI_QUEUE_PRIORITY, A830_HFI_QUEUE_ID_DBG) == 0xA02u &&
                   A830_HFI_QUEUE_OFFSET(A830_HFI_QUEUE_ID_DBG) + A830_HFI_QUEUE_DWORDS * 4u == A830_GMU_HFI_BYTES,
                   "HFI queue table fits the 16 KiB HFI region");
A830_STATIC_ASSERT(A830_HFI_IFPC_HYSTERESIS == A830_XO_HZ / 1000u * 300u / 1000u, "IFPC hysteresis = 300 us of XO");
/* RPMh 与 SCM（ARCH 4.3.2、4.4.1、4.7.7） */
A830_STATIC_ASSERT(A830_CN0_VOTE_ON == A830_BCM_TCS_CMD(1, 1, 0, 1) && A830_CN0_VOTE_OFF == A830_BCM_TCS_CMD(1, 0, 0, 0),
                   "CN0 votes 0x60000001 / 0x40000000");
A830_STATIC_ASSERT(A830_DEP_VOTE(A830_DEP_CX_NONE, 3u) == 0xFFFFC3FFu && A830_DEP_VOTE_LINUX(A830_DEP_CX_NONE, 3u) == 0x0FFFC3FFu,
                   "dependency vote, KGSL and Linux forms");
A830_STATIC_ASSERT(A830_ARC_VOTE(2u, 1u, 0x80u) == 0x00800102u, "ARC vote = vlvl<<16 | sec<<8 | pri");
A830_STATIC_ASSERT(A830_SCM_GPU_INIT_REQ == (A830_SCM_GPU_REQ_ALWAYS_EN | A830_SCM_GPU_REQ_TSENSE_EN), "GPU_INIT_REGS x2 = 0x9");
/* GPU VA 与固件（ARCH 4.6.2、4.9、4.11） */
A830_STATIC_ASSERT(A830_SQE_IMAGE_BYTES == 0x1B510u && A830_SQE_IMAGE_BYTES <= A830_GPU_VA_SQE_BYTES &&
                   A830_AQE_IMAGE_BYTES == 0x62F8u && A830_AQE_IMAGE_BYTES <= A830_GPU_VA_AQE_BYTES, "microcode fits its VA");
A830_STATIC_ASSERT(A830_GPU_VA_SQE + A830_GPU_VA_SQE_BYTES <= A830_GPU_VA_AQE && A830_GPU_VA_AQE + A830_GPU_VA_AQE_BYTES <= A830_GPU_VA_RING &&
                   A830_GPU_VA_RING % A830_GPU_VA_RING_BYTES == 0u && A830_GPU_VA_RING + A830_GPU_VA_RING_BYTES <= A830_GPU_VA_MEMPTRS &&
                   A830_GPU_VA_PWRUP == A830_GPU_VA_MEMPTRS + A830_GPU_VA_KERNEL_PAGE_BYTES &&
                   A830_GPU_VA_SCRATCH == A830_GPU_VA_PWRUP + A830_GPU_VA_KERNEL_PAGE_BYTES &&
                   A830_GPU_VA_SCRATCH + A830_GPU_VA_KERNEL_PAGE_BYTES <= A830_GPU_VA_GMEM, "CB0 kernel layout");
A830_STATIC_ASSERT(A830_GPU_VA_UCHE_TRAP >= 0x100000000ull && A830_GPU_VA_CLIENT_END_4G == 0x100000000ull, "trap beyond 32-bit input");
A830_STATIC_ASSERT(A830_GPU_VA_UCHE_TRAP >= A830_GPU_VA_CLIENT_END_16G && A830_GPU_VA_CLIENT_END_16G == 0x400000000ull,
                   "trap beyond the 34-bit input of pagani-gpu-va=16");
A830_STATIC_ASSERT(A830_ZAP_FW_FILE_BYTES == 0x2F38u && A830_ZAP_METADATA_BYTES == 0x94u + (0x2F38u - 0x2000u) &&
                   A830_ZAP_METADATA_BYTES <= 0x1000u && A830_ZAP_MEM_SETUP_BYTES <= A830_ZAP_BYTES, "ZAP image (ARCH 4.11)");
A830_STATIC_ASSERT(A830_MEMPTRS_BV_RPTR == 8u && A830_MEMPTRS_BV_FENCE == 12u, "memptrs layout (ARCH 4.13.1)");
/* DPU 与面板（ARCH 5.3.3–5.3.4） */
A830_STATIC_ASSERT(SM8750_MDP_PHYS + SM8750_MDP_INTF1 == 0x0AE36000ull && SM8750_MDP_PHYS + SM8750_MDP_CTL(0) == 0x0AE16000ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_SSPP_VIG(0) == 0x0AE05000ull && SM8750_MDP_PHYS + SM8750_MDP_SSPP_DMA(5) == 0x0AE2F000ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_INTF1_INTR_EN == 0x0AE361C0ull &&
                   SM8750_MDP_PHYS + SM8750_MDP_INTF1_TEAR_INTR_CLEAR == 0x0AE36808ull, "DPU addresses");
A830_STATIC_ASSERT(PKX110_PANEL_FRAME_BYTES == 0xC3F000u && PKX110_SCANOUT_BUF(2) == 0xFE07E000ull &&
                   PKX110_SCANOUT_BUF(3) <= PKX110_SPLASH_PHYS + PKX110_SPLASH_BYTES, "three scanout buffers fit the splash region");

/* ===================================================================================================================
 * 21. 集成时并入的补充（各模块实现时在本地“A830Regs.h additions”块里补的事实，集成步骤统一移到这里）
 *     来源同上：[MESA] a8xx_regs.txt / adreno_pm4.xml / a6xx_enums.xml，[KGSL] gen8_reg.h、adreno_hfi.h，
 *     [LNX] a8xx_gpu.c、a6xx_gmu.c、qcom_aoss.c。寄存器偏移已加进 tests/test_a830regs.c 的 Mesa 逐项比对。
 * =================================================================================================================== */
/* RBBM 状态与 SECVID（GX）[MESA][KGSL GEN8_RBBM_SECVID_TSB_STATUS_LO/HI] */
#define A8XX_RBBM_GFX_STATUS1           0x00016u
#define A8XX_RBBM_LPAC_STATUS           0x00018u
#define A8XX_RBBM_GFX_BR_STATUS         0x0001Au
#define A8XX_RBBM_GFX_BV_STATUS         0x0001Cu
#define A8XX_RBBM_MISC_STATUS           0x0001Eu
#define A8XX_RBBM_MISC_STATUS_SMMU_STALLED_ON_FAULT (1u << 0)   /* 挂死时 SMMU 正 stall：不判挂死（Linux） */
#define A8XX_RBBM_SECVID_TSB_STATUS     0x0FC00u       /* reg64：TSB 写错误地址 */
#define A8XX_RBBM_SECVID_TSB_STATUS_HI  0x0FC01u       /* [16:0] 地址 48:32，[31:23] MID */
/* CP 故障与恢复 [LNX a8xx_recover、a8xx_cp_hw_err_irq][KGSL CP_SW_*] */
#define A830_CP_SQE_CNTL_HALT           0x00000003u    /* 恢复：GX 在电时停 SQE */
#define A8XX_CP_SQE_STAT_PC             0u             /* CP_SQE_STAT_ADDR_PIPE 下标 0：SQE PC */
#define A8XX_CP_SQE_STAT_OPCODE         1u             /* 下标 1：出错的操作码 */
#define A8XX_CP_SW_FAULT_OPCODE_ERROR   (1u << 8)      /* CP_INTERRUPT_STATUS_PIPE */
#define A8XX_CP_SW_FAULT_REG_PROTECTION (1u << 10)
#define A8XX_GBIF_CX_CONFIG_CLOCK_GATING (1u << 0)     /* GMU 启动时置位；HWCG 关时清（Linux） */
/* GMU 冷启动与中断接线 [LNX a6xx_gmu_start][ARCH 4.7.9、4.12.1] */
#define A830_GMU_LEGACY_INIT_DONE       0xBABEFACEu    /* 核版本 ≤ 0x20010004 的 CM3_FW_INIT_RESULT */
#define A830_SPI_LEVEL_READBACK         0xA003u        /* armcpu_spi_attach 读回：电平、Group1、使能、优先级 0xA0 */
#define A830_SPI_READBACK_MASK          0xFF07u
#define A830_AHB_FENCE_POLLS            100u           /* IFPC：AHB_FENCE_CTRL 轮询次数，间隔 1 µs [KGSL gen8_irq_poll_fence] */
/* HFI 布局 [KGSL adreno_hfi.h][ARCH 0.3、4.7.5] */
#define A830_HFI_KGSL_QTBL_HEADERS      17u            /* KGSL HFI_QUEUE_HDR_MAX：848 = ALIGN(24 + 17×48, 16) */
#define A830_HFI_KGSL_DBG_PRIORITY      40u            /* KGSL HFI_DBG_PRI（Linux 布局三条队列都是 10） */
#define A830_HFI_MAX_PAYLOAD            254u           /* 头的 size 字段 8 位：含头 255 dword */
/* hfi_bwtable_cmd 的 dword 下标（头 = 0）与 ACD 表 [KGSL adreno_hfi.h、gen8_gmu_acd_probe] */
#define A830_HFI_BW_LEVEL_NUM           1u
#define A830_HFI_BW_CNOC_CMDS           2u
#define A830_HFI_BW_DDR_CMDS            3u
#define A830_HFI_BW_CNOC_WAIT           4u
#define A830_HFI_BW_DDR_WAIT            5u
#define A830_HFI_BW_CNOC_ADDRS          6u                                                        /* [6] */
#define A830_HFI_BW_CNOC_DATA           (A830_HFI_BW_CNOC_ADDRS + A830_HFI_BW_MAX_CNOC_CMDS)      /* [2][6] */
#define A830_HFI_BW_DDR_ADDRS           (A830_HFI_BW_CNOC_DATA + A830_HFI_BW_MAX_CNOC_LEVELS * A830_HFI_BW_MAX_CNOC_CMDS)  /* [8] */
#define A830_HFI_BW_DDR_DATA            (A830_HFI_BW_DDR_ADDRS + A830_HFI_BW_MAX_DDR_CMDS)        /* [16][8] */
#define A830_HFI_ACD_VERSION_IDX        1u
#define A830_HFI_ACD_ENABLE_IDX         2u
#define A830_HFI_ACD_STRIDE_IDX         3u
#define A830_HFI_ACD_LEVELS_IDX         4u
#define A830_HFI_ACD_DATA_IDX           5u
#define A830_HFI_ACD_TABLE_VERSION      1u
#define A830_HFI_ACD_TABLE_STRIDE       1u
/* AOSS QMP 描述符的其余偏移与链路状态 [LNX qcom_aoss.c]；平台层 Sm8750AossQmp.h 自带同值枚举，测试逐项比对 */
#define SM8750_AOSS_QMP_DESC_FEATURES   0x08u
#define SM8750_AOSS_QMP_UCORE_LINK_STATE 0x0Cu
#define SM8750_AOSS_QMP_UCORE_LINK_STATE_ACK 0x10u
#define SM8750_AOSS_QMP_UCORE_CH_STATE  0x14u
#define SM8750_AOSS_QMP_UCORE_CH_STATE_ACK 0x18u
#define SM8750_AOSS_QMP_UCORE_MBOX_SIZE 0x1Cu
#define SM8750_AOSS_QMP_UCORE_MBOX_OFFSET 0x20u
#define SM8750_AOSS_QMP_MCORE_LINK_STATE 0x24u
#define SM8750_AOSS_QMP_MCORE_LINK_STATE_ACK 0x28u
#define SM8750_AOSS_QMP_MCORE_CH_STATE  0x2Cu
#define SM8750_AOSS_QMP_MCORE_CH_STATE_ACK 0x30u
#define SM8750_AOSS_QMP_STATE_UP        0x0000FFFFu
#define SM8750_AOSS_QMP_STATE_DOWN      0xFFFF0000u
/* S8 V9c：A8XX 2D 引擎（A2D）实心填充，照 Turnip r2d 路径（tu_clear_blit.cc）[MESA a8xx_regs.txt、adreno_pm4.xml] */
#define A8XX_PM4_CP_WAIT_MEM_WRITES     0x12u
#define A8XX_PM4_CP_BLIT                0x2Cu          /* 负载：OP [3:0] */
#define A8XX_CP_BLIT_OP_SCALE           3u
#define A8XX_EVENT_CCU_CLEAN_COLOR      0x21u          /* vgt_event_type（A7XX 起） */
#define A8XX_GRAS_A2D_BLT_CNTL          0x08500u
#define A8XX_GRAS_A2D_DEST_TL           0x08505u       /* a6xx_reg_xy：X [13:0]，Y [29:16] */
#define A8XX_GRAS_A2D_DEST_BR           0x08506u
#define A8XX_RB_CCU_CACHE_CNTL          0x088E5u       /* COLOR_OFFSET [13:0]>>12、COLOR_CACHE_SIZE [15:14]、DEPTH_OFFSET [29:16]>>12、DEPTH_CACHE_SIZE [31:30] */
#define A8XX_RB_A2D_BLT_CNTL            0x08C00u
#define A8XX_RB_A2D_PIXEL_CNTL          0x08C01u
#define A8XX_RB_A2D_DEST_BUFFER_INFO    0x08C17u       /* COLOR_FORMAT [7:0]、TILE_MODE [9:8]、COLOR_SWAP [11:10] */
#define A8XX_RB_A2D_DEST_BUFFER_BASE    0x08C18u       /* reg64，64 字节对齐 */
#define A8XX_RB_A2D_DEST_BUFFER_PITCH   0x08C1Au       /* 字节 >> 6；单行缓冲为 0 */
#define A8XX_RB_A2D_CLEAR_COLOR_DW0     0x08C2Cu       /* DW0..DW3 */
#define A8XX_SP_A2D_OUTPUT_INFO         0x0A9BFu       /* HALF [0]、IFMT_TYPE [2:1]、COLOR_FORMAT [10:3]、SRGB [11]、MASK [15:12] */
#define A8XX_TPL1_A2D_BLT_CNTL          0x0B2D2u       /* RAW_COPY [0]、TYPE [31:29] */
#define A8XX_FMT6_32_UINT               0x4Bu          /* a6xx_enums.xml */
#define A8XX_R2D_INT32                  7u
#define A8XX_OUTPUT_IFMT_2D_UINT        2u
#define A8XX_TEX_2D                     1u
#define A8XX_A2D_BLT_CNTL(fmt, ifmt)    ((1u << 7) | (((uint32_t)(fmt) & 0xFFu) << 8) | (0xFu << 20) | (((uint32_t)(ifmt) & 7u) << 24))
#define A8XX_SP_A2D_OUTPUT_INFO_VALUE(type, fmt) ((((uint32_t)(type) & 3u) << 1) | (((uint32_t)(fmt) & 0xFFu) << 3) | (0xFu << 12))
#define A8XX_TPL1_A2D_BLT_CNTL_TYPE(t)  (((uint32_t)(t) & 7u) << 29)
#define A8XX_REG_XY(x, y)               (((uint32_t)(x) & 0x3FFFu) | (((uint32_t)(y) & 0x3FFFu) << 16))
/* A830 sysmem 的 CCU 布局（Mesa fd6_calc_gmem_cache_offsets，A830：6 个 CCU、12 MiB GMEM）：深度 0x870000、颜色 0x9F0000 */
#define A830_CCU_SYSMEM_DEPTH_OFFSET    0x00870000u
#define A830_CCU_SYSMEM_COLOR_OFFSET    0x009F0000u
#define A830_RB_CCU_CACHE_CNTL_SYSMEM   ((A830_CCU_SYSMEM_COLOR_OFFSET >> 12) | ((A830_CCU_SYSMEM_DEPTH_OFFSET >> 12) << 16))

A830_STATIC_ASSERT(A830_RB_CCU_CACHE_CNTL_SYSMEM == 0x087009F0u, "A8XX RB_CCU_CACHE_CNTL for sysmem");
A830_STATIC_ASSERT(A8XX_A2D_BLT_CNTL(A8XX_FMT6_32_UINT, A8XX_R2D_INT32) == 0x07F04B80u, "A2D_BLT_CNTL: solid R32_UINT, mask 0xf");
A830_STATIC_ASSERT(A830_HFI_BW_DDR_DATA + A830_HFI_BW_MAX_LEVELS * A830_HFI_BW_MAX_DDR_CMDS == A830_HFI_BW_TABLE_DWORDS,
                   "hfi_bwtable_cmd field indexes span the 160-dword table");
A830_STATIC_ASSERT(A830_HFI_KGSL_QUEUE_OFFSET(0) == ((24u + A830_HFI_KGSL_QTBL_HEADERS * 48u + 15u) & ~15u),
                   "KGSL queue table: 17 headers before the first queue");
A830_STATIC_ASSERT(A8XX_CP_SW_FAULT_OPCODE_ERROR == (1u << 8) && A8XX_RBBM_MISC_STATUS == 0x1Eu, "CP/RBBM fault bits");

#endif /* A830_REGS_H */

/* Input: references/UniXNU-Adreno830/Adreno830Board.h */
/* SPDX-License-Identifier: MIT */
#ifndef ADRENO830_BOARD_H
#define ADRENO830_BOARD_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>
/* Input: references/UniXNU-Adreno830/A830Profile.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_PROFILE_H
#define A830_PROFILE_H
#include <stdint.h>

/* Bring-up profile, boot-arg pagani-gpu-profile (Adreno830Start sets it before S1):
 *  - A830ProfileAnnibale (1, default): the sequences and values the REDMI K90 (annibale, same SM8750/A830) port
 *    proved on hardware under XNU, where they differ from the design (docs/ARCHITECTURE.md section 11 and
 *    the annibale table); 13T measurements still win (power-up, PLL, host rail and DDR votes, SCM init).
 *  - A830ProfileDesign (0): the design defaults derived from Linux/KGSL.
 * Every module reads it at run time through adreno830_profile(); host tests set adreno830_profile_value. */
enum {A830ProfileDesign = 0, A830ProfileAnnibale = 1, A830ProfileCount = 2};

#ifdef __cplusplus
extern "C" {
#endif
/* Weak so that every translation unit may define it; the linker keeps one. */
__attribute__((weak)) volatile uint32_t adreno830_profile_value = A830ProfileAnnibale;
#ifdef __cplusplus
}
#endif

static __attribute__((unused)) inline uint32_t adreno830_profile(void)
{
    return adreno830_profile_value;
}
static __attribute__((unused)) inline int adreno830_annibale(void)
{
    return adreno830_profile() == A830ProfileAnnibale;
}
#endif

/* Input: references/UniXNU-Adreno830/NativeAdrenoKopt.h */
/* SPDX-License-Identifier: MIT */
#ifndef NATIVE_ADRENO_KOPT_H
#define NATIVE_ADRENO_KOPT_H
#include <stdint.h>

/* pagani-gpu-kopt=<bits> (ARCHITECTURE 3.6): one bit per kernel-side latency change of 2026-10-31, all on unless the boot argument says
 * otherwise, so that a change can be turned back off to compare it on the device; 0 is the behaviour before them, meter line included.
 * S0 refuses other bits and stores the value (NativeAdrenoMemory::setKopt) before anything reads it; it never changes afterwards. */
enum : uint32_t {
    NativeAdrenoKoptPoolZero=1u<<0,     /* a pooled BO is zeroed after the Memory lock is dropped, not under it */
    NativeAdrenoKoptContiguous=1u<<1,   /* a BO outside the pool asks for a contiguous run only up to 128 KiB, and backs off after a failure */
    NativeAdrenoKoptAliasOnce=1u<<2,    /* a map that is not exclusive takes preflight's alias pass: the table transaction does not repeat it */
    NativeAdrenoKoptRuns=1u<<3,         /* cache maintenance through a kernel mapping pins the CPU for 64 pages at a time, not the whole range */
    NativeAdrenoKoptMeter=1u<<4,        /* the longest call and lock wait, for the meter line (ARCHITECTURE 8.8) */
    NativeAdrenoKoptVmClock=1u<<5,      /* the VM's phase counters run: native_adreno_vm_now_us is set at publication */
    NativeAdrenoKoptAll=(1u<<6)-1u,
};
extern "C" volatile uint32_t native_adreno_kopt;
static __attribute__((unused)) inline bool NativeAdrenoKoptOn(uint32_t bit) {return (native_adreno_kopt&bit)!=0;}
#endif


/* The only input of the A830 driver: the board fills this structure from its build-time device-tree constants and the
 * boot arguments, then calls adreno830_start(). The driver never reads the ADT or a device repository header; it reads
 * no boot argument itself either (the board passes a getter to Adreno830ParseKnobs below). Every address is physical,
 * every interrupt is a GIC INTID (SPI + 32). */
enum {Adreno830BoardMagic=0x41383342 /* 'A83B' */,Adreno830BoardVersion=1};
/* Adreno830LevelMax: the most GPU levels one table holds, the 11 every bin has plus the speed-bin additions of
 * ARCHITECTURE 4.1.4 (KGSL_MAX_PWRLEVELS); GMU levels run 1..count, 0 is off. */
enum {Adreno830BinCount=6,Adreno830BinSkus=4,Adreno830LevelMax=16};

struct Adreno830Window {uint64_t phys,bytes;};
struct Adreno830Level {             /* one GPU frequency (ascending; GMU level 0 = off is not in the table) */
    uint32_t khz,vlvl;               /* qcom,gpu-freq / qcom,level */
    uint8_t bus_min,bus,bus_max;     /* qcom,bus-min / bus-freq / bus-max */
    uint8_t reserved;
    uint32_t acd;                    /* qcom,acd-level, 0 = none */
};
static_assert(sizeof(Adreno830Level)==16 && offsetof(Adreno830Level,acd)==12,
              "the generated Sm8750GpuLevel tables are handed over as they are");
struct Adreno830Firmware {const uint8_t *bytes;uint64_t length;uint8_t sha256[32];};   /* length: embedded; sha256: pinned */
/* LLCC v6 windows of the runtime DT cache-controller@24800000 (ARCHITECTURE 3.2 B, 4.15), in reg-names order. */
enum Adreno830Llcc : unsigned {Adreno830Llcc0,Adreno830Llcc1,Adreno830Llcc2,Adreno830Llcc3,Adreno830LlccBroadcastOr,
                               Adreno830LlccBroadcastAnd,Adreno830LlccWindows};

/* Boot-argument knobs (ARCHITECTURE 3.6), in this order. Adreno830ParseKnobs sets bit (1 << index) of Adreno830Board::flags
 * for every knob given on the command line, so a stage can tell a default from an explicit value (coherent, perf, ddr). */
enum Adreno830Knob : uint32_t {
    Adreno830KnobStop,Adreno830KnobStatus,Adreno830KnobAsync,Adreno830KnobRails,Adreno830KnobDdrBoot,Adreno830KnobDdrFloor,
    Adreno830KnobActlr,Adreno830KnobCoherent,Adreno830KnobDcvs,Adreno830KnobDcvsMin,Adreno830KnobDcvsMax,Adreno830KnobPerf,
    Adreno830KnobLlcc,Adreno830KnobSpeedbin,Adreno830KnobAcd,Adreno830KnobHfi,Adreno830KnobDiag,Adreno830KnobQmp,
    Adreno830KnobCohtest,Adreno830KnobVa,
    /* M13 single-variable switches the design leaves unnamed (IMPLEMENTATION_PLAN M13 c, e, f; ARCHITECTURE 4.4.2, 4.17):
     * all default to the design's P0 (no slumber, no IFPC, no CX_AHB timeout detection). */
    Adreno830KnobSlumber,Adreno830KnobIfpc,Adreno830KnobAhbTimeout,
    /* The bring-up profile (A830Profile.h): 1 annibale (default), 0 design; S0 checks it and sets adreno830_profile_value
     * before anything reads it. HWSCHED is reserved: 0 only, S0 refuses anything else (reason 24) until the GMU hardware
     * scheduler is built (annibale kernel-sequences section 14 row 1: RB is the main line, HWSCHED the proven fallback). */
    Adreno830KnobProfile,Adreno830KnobHwsched,
    /* The bring-up register trace (A830Trace.h, ARCHITECTURE 8.7): 1 (default while the bring-up runs) every register
     * access and SMC of the bring-up and of the power/recovery operations goes to the ramoops log before it is made, polls
     * and sequential blocks counted; 2 the same with a line for every access; 0 off. Nothing is written while BootProgress's
     * log is off (pagani-ramoops=0) or absent. */
    Adreno830KnobTrace,
    /* Performance switches of the annibale profile (both 0 = the first round as measured, 2026-10-30):
     *  - pagani-gpu-maxlevel=n (0..Adreno830LevelMax): the GMU gets the whole DT-derived level table the design profile
     *    builds (A830Votes, option A830VotesFullTable) instead of annibale's 160/222/342 MHz points, everything else of the
     *    profile kept, and the DCVS ceiling is GMU level n (n beyond the table: its top) instead of 342 MHz, still under the
     *    ACD-off 734 MHz ceiling, an explicit pagani-gpu-dcvs-max and the thermal rule (A830Dcvs). In the design profile
     *    (whose table is already whole) n is only that ceiling.
     *  - pagani-gpu-irq=1: S8 attaches GPU interrupt 332 as the design does and unmasks the ring fence interrupt only
     *    (A830IrqConfig::own_mask), so fence waits wake on it; a refused attach or a fence interrupt that never arrives
     *    leaves the polled fences of the first round (irq_off bit 0), never a failure. No effect in the design profile
     *    (332 is its hard dependency there). */
    Adreno830KnobMaxLevel,Adreno830KnobIrq,
    /* pagani-gpu-ttarget=<C> (50..100, default 95): the target temperature of the design profile's thermal loop (A830Dcvs,
     * ARCHITECTURE 4.16); the annibale profile keeps its 70/60 C rule. */
    Adreno830KnobTtarget,
    /* pagani-screenoff=<bits> (default 0), shared with the board's other drivers (bit 0 the CPU governor, bit 2 the panel):
     * bit 1 lets the GPU slumber while the display is off (A830PowerConfig::screenSlumber, CX kept), bit 3 with the full
     * collapse instead. Other bits are not the GPU's: S0 checks no range. */
    Adreno830KnobScreenOff,
    /* pagani-gpu-kopt=<bits> (default NativeAdrenoKoptAll): the kernel-side latency changes of 2026-10-31, a bit each (NativeAdrenoKopt.h);
     * S0 refuses any other bit. The last knob this board word has room for: the pool flag takes bit 31. */
    Adreno830KnobKopt,Adreno830KnobCount
};
static_assert(uint32_t(Adreno830KnobCount)<=31,"Adreno830Board::flags: a bit per knob, then Adreno830BoardFlagPool");
enum : uint32_t {
    Adreno830StopNever=0xffffffff,   /* knobs.stop when pagani-gpu-stop is absent */
    Adreno830BoardFlagPool=1u<<Adreno830KnobCount,   /* pagani-gpu-pool was given (pool_mib) */
};

struct Adreno830Board {
    uint32_t magic,version;
    Adreno830Window gpu,rscc,cx_dbgc,cx_misc,gmu,gmu_ao,gpucc,gcc,smmu,cmd_db,smem,zap,qfprom,rsc_drv2,
                    aoss_msgram,ipcc,tsens_tm;           /* the last three are optional: the M3 QMP step, M11 thermal */
    Adreno830Window llcc[Adreno830LlccWindows];      /* optional (M11): zero windows leave the LLCC slices untouched */
    uint32_t chip_id,soc_id;                          /* 0x44050001, 618 */
    uint32_t irq_gpu,irq_cx_host,irq_hfi,irq_gmu;    /* 332, 112, 336, 337 */
    uint32_t irq_smmu_global,irq_smmu_cb[4];         /* 706, 710..713 */
    uint32_t irq_scm_waitq;                          /* 994 */
    uint16_t sid_gpu,sid_lpac,sid_gmu;               /* 0, 1, 5 */
    uint8_t slot_gpu,slot_lpac,slot_gmu;             /* preferred 0, 3, 1 */
    uint8_t cb_gpu,cb_gmu;                           /* 0, 2 */
    uint32_t smmu_actlr;                             /* 0x303 */
    uint32_t pool_mib;                               /* 512 */
    uint32_t qfprom_speedbin_offset,speedbin_bits;   /* 0x138, 9 */
    const Adreno830Level *levels[Adreno830BinCount];uint8_t level_count[Adreno830BinCount];uint8_t initial_level[Adreno830BinCount];
    uint32_t bin_speed[Adreno830BinCount],bin_sku_count[Adreno830BinCount],bin_sku[Adreno830BinCount][Adreno830BinSkus];
    uint32_t common_level_count;                     /* 11: the <= 900 MHz levels every bin has */
    const uint32_t *ddr_kbps;uint8_t ddr_levels;     /* 12 levels */
    uint32_t cnoc_levels[2];                         /* {0, 100} */
    uint32_t gmu_khz[2],gmu_vlvl[2];                 /* {500000, 650000}, {0x40, 0x80} */
    uint32_t ubwc_mode,highest_bank_bit,min_access_length;
    Adreno830Firmware gmu_fw,sqe_fw,aqe_fw,zap_fw;
    uint32_t flags;                                  /* Adreno830Knob bits and Adreno830BoardFlag*: boot arguments given */
    struct Adreno830Knobs {uint32_t stop,status,async,rails,ddr_boot,ddr_floor,actlr,coherent,
                           dcvs,dcvs_min_mhz,dcvs_max_mhz,perf,llcc,speedbin,acd,hfi,diag,
                           qmp,cohtest,va,
                           slumber,ifpc,ahbto,          /* slumber 0 off, 1 P1 full, 2 P1 keeping CX; ifpc 0/1 (P2); ahbto 0/1 */
                           profile,hwsched,             /* profile A830Profile* (0/1); hwsched 0 (reserved) */
                           trace,                       /* 0 off, 1 bring-up trace (default), 2 every access */
                           maxlevel,irq,                /* maxlevel 0 or a GMU level (1..16); irq 0/1 (annibale profile) */
                           ttarget,                     /* design thermal loop target, whole degrees C (50..100) */
                           screenoff,                   /* pagani-screenoff bits (the GPU's: 1 slumber while dark, 3 full) */
                           kopt;} knobs;                /* pagani-gpu-kopt bits (NativeAdrenoKopt*) */
    uint32_t system_diag;                            /* pagani-diag: not a knob of this driver (no flag bit, no table row, 0 when absent) */
};
static_assert(sizeof(Adreno830Board::Adreno830Knobs)==Adreno830KnobCount*sizeof(uint32_t),"one word per knob, in Adreno830Knob order");

/* Boot-argument names and fields, in Adreno830Knob order. "pagani-gpu" itself is the board's master switch, not a knob. */
using Adreno830KnobField=uint32_t Adreno830Board::Adreno830Knobs::*;
inline constexpr struct {const char *name;Adreno830KnobField field;} Adreno830KnobTable[Adreno830KnobCount]={
    {"pagani-gpu-stop",&Adreno830Board::Adreno830Knobs::stop},
    {"pagani-gpu-status",&Adreno830Board::Adreno830Knobs::status},
    {"pagani-gpu-async",&Adreno830Board::Adreno830Knobs::async},
    {"pagani-gpu-rails",&Adreno830Board::Adreno830Knobs::rails},
    {"pagani-gpu-ddr",&Adreno830Board::Adreno830Knobs::ddr_boot},
    {"pagani-gpu-ddr-floor",&Adreno830Board::Adreno830Knobs::ddr_floor},
    {"pagani-gpu-actlr",&Adreno830Board::Adreno830Knobs::actlr},
    {"pagani-gpu-coherent",&Adreno830Board::Adreno830Knobs::coherent},
    {"pagani-gpu-dcvs",&Adreno830Board::Adreno830Knobs::dcvs},
    {"pagani-gpu-dcvs-min",&Adreno830Board::Adreno830Knobs::dcvs_min_mhz},
    {"pagani-gpu-dcvs-max",&Adreno830Board::Adreno830Knobs::dcvs_max_mhz},
    {"pagani-gpu-perf",&Adreno830Board::Adreno830Knobs::perf},
    {"pagani-gpu-llcc",&Adreno830Board::Adreno830Knobs::llcc},
    {"pagani-gpu-speedbin",&Adreno830Board::Adreno830Knobs::speedbin},
    {"pagani-gpu-acd",&Adreno830Board::Adreno830Knobs::acd},
    {"pagani-gpu-hfi",&Adreno830Board::Adreno830Knobs::hfi},
    {"pagani-gpu-diag",&Adreno830Board::Adreno830Knobs::diag},
    {"pagani-gpu-qmp",&Adreno830Board::Adreno830Knobs::qmp},
    {"pagani-gpu-cohtest",&Adreno830Board::Adreno830Knobs::cohtest},
    {"pagani-gpu-va",&Adreno830Board::Adreno830Knobs::va},
    {"pagani-gpu-slumber",&Adreno830Board::Adreno830Knobs::slumber},
    {"pagani-gpu-ifpc",&Adreno830Board::Adreno830Knobs::ifpc},
    {"pagani-gpu-ahbto",&Adreno830Board::Adreno830Knobs::ahbto},
    {"pagani-gpu-profile",&Adreno830Board::Adreno830Knobs::profile},
    {"pagani-gpu-hwsched",&Adreno830Board::Adreno830Knobs::hwsched},
    {"pagani-gpu-trace",&Adreno830Board::Adreno830Knobs::trace},
    {"pagani-gpu-maxlevel",&Adreno830Board::Adreno830Knobs::maxlevel},
    {"pagani-gpu-irq",&Adreno830Board::Adreno830Knobs::irq},
    {"pagani-gpu-ttarget",&Adreno830Board::Adreno830Knobs::ttarget},
    {"pagani-screenoff",&Adreno830Board::Adreno830Knobs::screenoff},
    {"pagani-gpu-kopt",&Adreno830Board::Adreno830Knobs::kopt}};
inline constexpr const char *Adreno830PoolKnobName="pagani-gpu-pool";
/* The system's diagnostic switch (BootProgress's stall probe, PaganiDiag): here it turns on the run-time lines of ARCHITECTURE 8.8 and 6.2
 * (adreno830_status_diag). The test images carry it; a default boot, and the loop images that have only the 32 KiB events ring, do not. */
inline constexpr const char *Adreno830SystemDiagName="pagani-diag";

/* Defaults of ARCHITECTURE 3.6: the host rail and DDR votes the author's build was measured with (rails 1, DDR level 11,
 * floor = the boot level), the fixed GMU level 2 (222 MHz) of pagani-gpu-dcvs=0, the 16 GiB CB0 aperture (2026-10-31: 32 client windows;
 * the context falls back to 4 GiB by itself without a 34-bit input or its 32 MiB of tables, pagani-gpu-va=4 asks for it). coherent defaults
 * to the S8 self-test, which a stage tells apart from an explicit 0 by the flag bit. The profile defaults to annibale; the
 * DCVS maximum stays the design's 734 MHz here, and the annibale profile caps the governor at 342 MHz unless
 * pagani-gpu-dcvs-max is given (A830Dcvs; the flag bit tells the two apart). The register trace is on while the bring-up
 * runs on hardware (it writes nothing unless BootProgress's ramoops log runs). pagani-gpu-maxlevel and pagani-gpu-irq
 * default to 0: the first round's three levels and polled fences. The design thermal loop aims at 95 C. */
static __attribute__((unused)) inline void Adreno830KnobDefaults(Adreno830Board::Adreno830Knobs *knobs)
{
    *knobs={};
    knobs->stop=Adreno830StopNever;knobs->status=1;knobs->rails=1;knobs->ddr_boot=11;knobs->ddr_floor=11;knobs->actlr=0x303;
    knobs->dcvs=1;knobs->dcvs_min_mhz=160;knobs->dcvs_max_mhz=734;knobs->perf=2;knobs->va=16;
    knobs->profile=A830ProfileAnnibale;knobs->hwsched=0;knobs->trace=1;knobs->ttarget=95;knobs->kopt=NativeAdrenoKoptAll;
}

/* Fill board->knobs, board->flags and board->pool_mib from a boot-argument getter (PE_parse_boot_argn on the device, a table in
 * the host tests). get returns true and the value when the argument is present. The board's own pool_mib and smmu_actlr are
 * the defaults of pagani-gpu-pool and pagani-gpu-actlr. Values are taken as given; adreno830_start validates them. */
static __attribute__((unused)) inline void Adreno830ParseKnobs(Adreno830Board *board,bool (*get)(void *cookie,const char *name,uint32_t *value),void *cookie)
{
    if(!board || !get)return;
    Adreno830KnobDefaults(&board->knobs);
    if(board->smmu_actlr)board->knobs.actlr=board->smmu_actlr;
    board->flags&=~((1u<<Adreno830KnobCount)-1u|Adreno830BoardFlagPool);
    for(unsigned i=0;i<Adreno830KnobCount;++i) {
        uint32_t value=0;
        if(get(cookie,Adreno830KnobTable[i].name,&value)) {board->knobs.*Adreno830KnobTable[i].field=value;board->flags|=1u<<i;}
    }
    uint32_t pool=0;
    if(get(cookie,Adreno830PoolKnobName,&pool)) {board->pool_mib=pool;board->flags|=Adreno830BoardFlagPool;}
    board->system_diag=0;
    (void)get(cookie,Adreno830SystemDiagName,&board->system_diag);
    /* pagani-gpu-ddr-floor defaults to the boot level, explicit or not: the host DDR vote is not lowered unless asked. */
    if(!(board->flags&(1u<<Adreno830KnobDdrFloor)))board->knobs.ddr_floor=board->knobs.ddr_boot;
}

#ifdef __cplusplus
extern "C" {
#endif
/* Synchronous bring-up of the stages S0..S10 (ARCHITECTURE 3.4); returns once the GPU runs, a stage failed, or the stage
 * selected by pagani-gpu-stop succeeded. Called once per boot; a second call is refused with kIOReturnBusy. */
IOReturn adreno830_start(const Adreno830Board *board);
#ifdef __cplusplus
}
#endif
#endif

/* Input: references/UniXNU-Adreno830/platform/sm8750/Sm8750Rpmh.h */
/* SPDX-License-Identifier: MIT */
#ifndef SM8750_RPMH_H
#define SM8750_RPMH_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Host side of RPMh for the SM8750 (A830) GPU driver, ARCHITECTURE 4.1.1 and 4.3:
 *  - a snapshot of the AOP command DB (DT reserved memory cmd-db@81c60000, 0x20000 bytes),
 *    taken with aligned 32-bit reads, and name lookups of ARC (slave 3), VRM (slave 4) and
 *    BCM (slave 5) entries with their aux data;
 *  - ARC level selection and BCM vote encoding;
 *  - N commands through an idle ACTIVE TCS of the apps RSC DRV-2 (0x16520000), the protocol
 *    of SOC kits/Sm8750Platform/Rpmh.h sm8750_rpmh_vrm_enable() as run on PKX110, generalized
 *    from three VRM commands to 1..16 commands of any slave type;
 *  - the DRV-2 lock shared with the touch rail votes;
 *  - the votes this driver holds itself on apps DRV-2 (mx/cx, CN0, DDR), with HLOS semantics,
 *    never revoked (4.2.3 D5, 4.3.3).
 * Two BCM encoders exist on purpose and must not be mixed (4.3.2): the GMU bandwidth table
 * (HFI M2, voted by the GMU through the GPU RSC; Linux a8xx: valid 0 at 0 kBps, ACV BIT(2)) and
 * the host votes (Linux HLOS interconnect: SH0/MC0/CN0 keepalive, never valid 0; ACV BIT(0)).
 * Formats follow Linux drivers/soc/qcom/cmd-db.c, rpmh-rsc.c, include/soc/qcom/tcs.h,
 * interconnect/qcom/bcm-voter.c, sm8750.c and KGSL adreno_rpmh.c. No allocation and no logging;
 * hardware is reached only through the callbacks. Only the ACTIVE set is ever written;
 * sleep/wake TCSes are never touched. */

/* Same shape and meaning as struct peripheral_io of SOC kits/Sm8750Platform/PeripheralIO.h:
 * 32-bit access at a byte offset inside one mapped window (Device-nGnRE), and a delay. A
 * distinct name keeps this header includable next to the kit headers. */
typedef struct Sm8750RpmhIo {
    void *context;
    uint32_t (*read)(void *context, uint32_t offset);
    void (*write)(void *context, uint32_t offset, uint32_t value);
    void (*delay)(void *context, unsigned microseconds);
} Sm8750RpmhIo;

/* Return codes: 0 or a negative errno value, the same numbers the SoC kit uses. */
enum {
    Sm8750RpmhOk = 0,
    Sm8750RpmhIoError = -5,         /* a TCS register did not read back what was written */
    Sm8750RpmhBusy = -16,           /* no idle ACTIVE TCS, or the DRV-2 lock was not free within 2 s */
    Sm8750RpmhNotFound = -19,       /* bad cmd-db magic, or no entry of that name */
    Sm8750RpmhArgument = -22,
    Sm8750RpmhRange = -34,          /* requested level above every level of the ARC */
    Sm8750RpmhNoData = -61,         /* dummy ARC: no level above the first one */
    Sm8750RpmhCorrupt = -71,        /* malformed cmd-db, wrong slave type, duplicate name, bad aux */
    Sm8750RpmhUnsupported = -95,    /* RSC version or TCS/command counts outside the SM8750 ones */
    Sm8750RpmhTimeout = -110,       /* TCS not complete after 2000 x 1 ms; that TCS is retained */
};

enum {
    /* cmd-db layout */
    Sm8750CmdDbBytes = 0x20000,
    Sm8750CmdDbMagic = 0x0c0330db,          /* bytes db 30 03 0c at +4 */
    Sm8750CmdDbSlaves = 8,                  /* 16-byte slave headers from +8 */
    Sm8750CmdDbDataOffset = 144,            /* entry tables and aux data are relative to here */
    Sm8750CmdDbEntryBytes = 24,
    Sm8750CmdDbSlaveArc = 3,
    Sm8750CmdDbSlaveVrm = 4,
    Sm8750CmdDbSlaveBcm = 5,
    Sm8750RpmhArcMaxLevels = 16,
    Sm8750RpmhMaxCommands = 16,

    /* apps RSC DRV-2 (DT apps_rsc_drv2: tcs-offset 0xd00, tcs-distance 0x2a0, tcs-config <2 3> first) */
    Sm8750RpmhTcsBase = 0xd00,              /* IRQ_ENABLE +0, IRQ_STATUS +4, IRQ_CLEAR +8 */
    Sm8750RpmhTcsStride = 0x2a0,
    Sm8750RpmhActiveTcs = 3,                /* TCS 0..2 */
    Sm8750RpmhMsgIdWrite = 0x00010108,      /* write, response required, 4 bytes */
    Sm8750RpmhCmdComplete = 0x00010100,     /* CMD_STATUS issued | completed */
    Sm8750RpmhAmcEnable = 0x00010000,
    Sm8750RpmhAmcTrigger = 0x01000000,
    Sm8750RpmhPollUs = 1000,
    Sm8750RpmhPolls = 2000,
    Sm8750RpmhReadbackTries = 100,          /* 1 us apart */
    Sm8750RpmhLockStepUs = 10,
    Sm8750RpmhLockSteps = 200000,           /* 2 s */
    Sm8750RpmhLockOwnerGpu = 0x41383330,    /* 'A830' */

    /* votes, ARCHITECTURE 4.3.2-4.3.3 */
    Sm8750RpmhLowSvs = 0x40,                /* RPMH_REGULATOR_LEVEL_LOW_SVS: cx/mx with pagani-gpu-rails=0 */
    Sm8750RpmhCn0On = 0x60000001,           /* host CN0 (x 0, y enable_mask); GMU CNOC table level 1 */
    Sm8750RpmhCn0Off = 0x40000000,          /* GMU CNOC table level 0 only: never a host vote */
    Sm8750RpmhSh0BusWidth = 16,             /* Linux a8xx_catalog.c A830 bcms */
    Sm8750RpmhMc0BusWidth = 4,
    Sm8750RpmhAcvGpuPerfmode = 1 << 2,      /* GMU bandwidth table only */
    Sm8750RpmhAcvPerfmodeKbps = 10687500,   /* GMU table: DDR level 7 and above */
    Sm8750RpmhAcvHlosEnable = 1 << 0,       /* host ACV: Linux sm8750.c bcm_acv.enable_mask */
    Sm8750RpmhBcmVoteMask = 0x3fff,
    Sm8750RpmhDdrDefaultLevel = 11,         /* pagani-gpu-ddr default (author's measured vote); floor = same */

    Sm8750RpmhKernelStackBytes = 16384,     /* XNU kernel thread stack */
};

/* Snapshot of the whole reserved region; only the snapshot is parsed. 128 KiB: a static object
 * or a one-time heap allocation at S0, never a local variable (the static assertion below says
 * why; build with -Wframe-larger-than to catch a stack copy). */
typedef struct Sm8750CmdDb {
    uint8_t snapshot[Sm8750CmdDbBytes];
    uint32_t bytes;                         /* Sm8750CmdDbBytes once copied, else 0 */
} Sm8750CmdDb;
#ifdef __cplusplus
static_assert(sizeof(Sm8750CmdDb) > 4 * Sm8750RpmhKernelStackBytes, "Sm8750CmdDb never fits a kernel stack");
#else
_Static_assert(sizeof(Sm8750CmdDb) > 4 * Sm8750RpmhKernelStackBytes, "Sm8750CmdDb never fits a kernel stack");
#endif

typedef struct Sm8750CmdDbEntry {
    uint32_t addr;                          /* RPMh address: slave type in [31:16] (checked), offset in [15:0] */
    uint32_t slave;                         /* slv_id of the slave header holding the entry */
    uint32_t aux_offset;                    /* byte offset of the aux data in the snapshot */
    uint32_t aux_len;
} Sm8750CmdDbEntry;

typedef struct Sm8750RpmhArc {
    uint32_t addr;
    uint16_t vlvl[Sm8750RpmhArcMaxLevels];  /* aux table: vlvl[hlvl], zero padded */
    uint8_t count;                          /* usable levels (KGSL adreno_rpmh_arc_cmds); 0 when absent */
    uint8_t present;                        /* 0: not in cmd-db, or a dummy entry */
    uint16_t aux_len;
} Sm8750RpmhArc;

typedef struct Sm8750RpmhBcm {
    uint32_t addr;
    uint32_t unit;                          /* aux le32 */
    uint16_t width;                         /* aux le16 */
    uint8_t vcd;
    uint8_t present;
    uint16_t aux_len;                       /* aux bytes; below 8 only for CN0, whose unit/width/vcd then stay 0 */
} Sm8750RpmhBcm;

enum {
    Sm8750RpmhResNone, Sm8750RpmhResGfx, Sm8750RpmhResMx, Sm8750RpmhResCx, Sm8750RpmhResGmxc,
    Sm8750RpmhResGbx, Sm8750RpmhResSh0, Sm8750RpmhResMc0, Sm8750RpmhResAcv, Sm8750RpmhResCn0,
};

/* Everything S0 needs from cmd-db. gfx/mx/cx and SH0/MC0/ACV/CN0 are required; gmxc and gbx
 * are optional, and a dummy gmxc counts as absent (KGSL build_dcvs_table). */
typedef struct Sm8750RpmhResources {
    uint32_t version;                       /* cmd-db word 0, diagnostics only */
    Sm8750RpmhArc gfx, mx, cx, gmxc, gbx;
    Sm8750RpmhBcm sh0, mc0, acv, cn0;
    uint32_t failed;                        /* Sm8750RpmhRes* of the first resource that failed */
} Sm8750RpmhResources;

typedef struct Sm8750RpmhCmd {
    uint32_t addr, data;
} Sm8750RpmhCmd;

typedef struct Sm8750RpmhRequest {
    Sm8750RpmhCmd cmd[Sm8750RpmhMaxCommands];
    uint32_t count;
    uint32_t wait_mask;                     /* WAIT_FOR_CMPL: all commands, or the BCM commit bits */
} Sm8750RpmhRequest;

typedef enum {
    Sm8750RpmhStepNone,
    Sm8750RpmhStepLock,
    Sm8750RpmhStepHardware,
    Sm8750RpmhStepSelect,
    Sm8750RpmhStepIrqMask,
    Sm8750RpmhStepProgram,
    Sm8750RpmhStepTrigger,
    Sm8750RpmhStepPoll,
    Sm8750RpmhStepCleanup,
    Sm8750RpmhStepDone,
} Sm8750RpmhStep;

/* Evidence of one TCS transaction for the status block ("TCS <slot> st<status> c<cmd0> ..."). */
typedef struct Sm8750RpmhResult {
    uint32_t hardware;                      /* DRV-2 +0x00: version major in [23:16] */
    uint32_t tcs;                           /* ACTIVE TCS used, 0xffffffff when none was claimed */
    uint32_t status;                        /* last TCS STATUS read (1 = idle) */
    uint32_t command[Sm8750RpmhMaxCommands];/* CMD_STATUS per command at the last poll */
    uint32_t config;                        /* DRV-2 +0x0c: NTCS [17:12], NCMD [31:27] */
    uint32_t busy;                          /* ACTIVE TCSes found not idle, bit n = TCS n */
    uint32_t irq_enable;                    /* IRQ_ENABLE before the request */
    uint32_t irq_status;                    /* IRQ_STATUS at completion */
    uint32_t polls;                         /* 1 ms completion polls */
    uint32_t lock_waits;                    /* 10 us waits for the DRV-2 lock */
    uint32_t step;                          /* Sm8750RpmhStep reached, or where it failed */
    uint32_t reg, value, expect;            /* failed read-back: register, value read, value written */
} Sm8750RpmhResult;

/* --- cmd-db ------------------------------------------------------------------------------ */

/* Copy the whole region with aligned 32-bit reads (Device memory: no memcpy). Checks the magic
 * first and reads nothing else when it is wrong. */
int Sm8750CmdDbCopy(const Sm8750RpmhIo *db, Sm8750CmdDb *out);

/* Find a unique entry by name (1..8 bytes, compared zero padded like Linux cmd_db_get_header)
 * in a slave of type `slave`. Slave headers end at the first slv_id 0; every entry table must
 * lie inside the snapshot; a name present twice is Corrupt; the entry's address must carry the
 * slave type in bits [31:16] and be 4-byte aligned; its aux data must lie inside the snapshot. */
int Sm8750CmdDbFind(const Sm8750CmdDb *db, const char *name, unsigned slave, Sm8750CmdDbEntry *entry);

/* ARC: vlvl table and usable level count. Dummy (all levels after the first are 0) returns
 * NoData with count 0 and the table filled. More than 16 usable levels is Corrupt. */
int Sm8750CmdDbArc(const Sm8750CmdDb *db, const char *name, uint32_t *addr,
    uint16_t vlvl[Sm8750RpmhArcMaxLevels], unsigned *count);
/* BCM: aux {le32 unit, le16 width, u8 vcd, u8 reserved}; fewer than 8 aux bytes is Corrupt. */
int Sm8750CmdDbBcm(const Sm8750CmdDb *db, const char *name, uint32_t *addr, uint32_t *unit,
    uint16_t *width, uint8_t *vcd);
/* VRM: base address, 16-byte aligned (voltage +0, enable +4, mode +8). */
int Sm8750CmdDbVrm(const Sm8750CmdDb *db, const char *name, uint32_t *addr);

/* Parse every resource of Sm8750RpmhResources. SH0, MC0 and ACV need their 8-byte aux, and SH0/MC0
 * a nonzero unit and width (their votes scale by the width and divide by the unit). CN0 needs only
 * its entry: the host vote and the GMU CNOC rows are constants, and the parser of the author's
 * PKX110-qualified build accepted a CN0 without aux; its aux is recorded when it has 8 bytes. The
 * resources found must have distinct addresses. On failure `out` keeps what was parsed and `failed`
 * names the resource (for a repeated address, the later one). */
int Sm8750RpmhResourcesParse(const Sm8750CmdDb *db, Sm8750RpmhResources *out);

/* --- levels and encoding ------------------------------------------------------------------ */

/* First hlvl whose vlvl >= `vlvl` (LOW_SVS 0x40 for pagani-gpu-rails=0; 1 gives the lowest
 * nonzero level); Range when every level is lower. */
int Sm8750RpmhArcLevel(const Sm8750RpmhArc *arc, uint32_t vlvl, uint32_t *hlvl);
/* hlvl of the highest vlvl (pagani-gpu-rails=1, the default). */
int Sm8750RpmhArcTop(const Sm8750RpmhArc *arc, uint32_t *hlvl);

/* BCM_TCS_CMD: commit<<30 | valid<<29 | (x & 0x3fff)<<14 | (y & 0x3fff). */
uint32_t Sm8750BcmCommand(int commit, int valid, uint32_t x, uint32_t y);

/* {mx, cx} when raising, {cx, mx} when lowering; waits on both. */
int Sm8750RpmhRailRequest(const Sm8750RpmhResources *res, uint32_t mx_hlvl, uint32_t cx_hlvl, int raise,
    Sm8750RpmhRequest *out);

/* Both DDR encoders return {SH0, MC0, ACV} with commit on the last BCM and wherever the next BCM
 * has another VCD, and wait_mask = the commit bits. SH0/MC0: peak = kbps*width/buswidth (buswidth
 * 16 and 4), vote = peak*1000/unit clamped to [1, 0x3fff], x = y = vote. */

/* GMU bandwidth table row (A830Votes, HFI BW_VOTE_TBL; never sent from apps DRV-2): 0 kBps gives
 * valid 0 for all three; ACV y = BIT(2) from 10687500 kBps, else 0. */
int Sm8750RpmhGmuBwRequest(const Sm8750RpmhResources *res, uint32_t kbps, Sm8750RpmhRequest *out);
/* Host DDR vote (apps DRV-2, HLOS identity): SH0/MC0 are keepalive, so 0 kBps still votes
 * x = y = 1 and never valid 0; ACV y = BIT(0) when kbps > 0, valid 0 only at 0 kBps. */
int Sm8750RpmhHostDdrRequest(const Sm8750RpmhResources *res, uint32_t kbps, Sm8750RpmhRequest *out);
/* Host CN0 vote: always 0x60000001 (keepalive; 0x40000000 belongs to the GMU CNOC table). */
int Sm8750RpmhHostCn0Request(const Sm8750RpmhResources *res, Sm8750RpmhRequest *out);

/* --- apps RSC DRV-2 ----------------------------------------------------------------------- */

/* Send `n` commands through an idle ACTIVE TCS and wait for completion. Thread context only:
 * it may wait 2 s for the lock and 2 s for the TCS.
 *  1. take the DRV-2 lock;
 *  2. DRV-2 +0x00 [23:16] selects the register layout as in Linux and the SoC kit: 3 (SM8750)
 *     or 2; anything else is refused. NTCS [17:12] and NCMD [31:27] in 3..16, n <= NCMD;
 *  3. the first of TCS 0..2 with CONTROL, CMD_ENABLE and WAIT_FOR_CMPL 0, its IRQ_STATUS bit 0
 *     and STATUS 1;
 *  4. clear its IRQ_ENABLE bit; per command MSGID 0x10108, ADDR, DATA; WAIT_FOR_CMPL =
 *     wait_mask; CMD_ENABLE = (1<<n)-1; CONTROL 0x10000, then trigger with 0x01010000. Every
 *     write except the trigger must read back within 100 x 1 us;
 *  5. every 1 ms, at most 2000 times: STATUS 1 and every CMD_STATUS has 0x10100 (and is not
 *     0xffffffff);
 *  6. CONTROL 0x10000 then 0, CMD_ENABLE 0, WAIT_FOR_CMPL 0, IRQ_CLEAR the TCS bit, put back
 *     the TCS's original IRQ_ENABLE bit keeping the others as read now.
 * A TCS that timed out is left triggered with its IRQ masked: it is never idle again, so it is
 * not reused, and its registers stay as evidence. A TCS that failed before the trigger is
 * cleaned as in step 6. Commands are checked first: 4-byte aligned address of slave 3, 4 or 5;
 * ARC data <= 0xff, VRM data < 0x2000, BCM data with bits 31 and 28 clear. */
int Sm8750RpmhWriteActive(const Sm8750RpmhIo *drv2, const Sm8750RpmhCmd *cmds, unsigned n,
    uint32_t wait_mask, Sm8750RpmhResult *result);
int Sm8750RpmhSend(const Sm8750RpmhIo *drv2, const Sm8750RpmhRequest *request, Sm8750RpmhResult *result);

/* DRV-2 lock (ARCHITECTURE 4.3.4). One 32-bit word, `sm8750_rpmh_drv2_owner`, defined weak in
 * every user (this file and SOC kits/Sm8750Platform/Rpmh.h for the touch votes), so the kernel
 * link keeps a single copy: 0 = free, any other value = owner. Acquire swaps 0 for `owner`
 * atomically, waiting 10 us between tries, at most 2 s; release stores 0. Must not be held
 * across Sm8750RpmhWriteActive, which takes it itself. `waits` (optional) gets the 10 us waits. */
int Sm8750RpmhDrv2Acquire(const Sm8750RpmhIo *io, uint32_t owner, uint32_t *waits);
void Sm8750RpmhDrv2Release(void);
uint32_t Sm8750RpmhDrv2Owner(void);

/* --- votes held by this driver (ARCHITECTURE 4.3.3), all ACTIVE ---------------------------- */

/* Defaults are the author's measured votes: rails at the table top, CN0 0x60000001, DDR level 11
 * with ACV BIT(0), floor = boot level. Nothing is ever revoked: apps DRV-2 holds one vote per
 * resource, UFS and MDP have none of their own, and boot-time votes cannot be read back
 * (4.2.3 D5, 4.3.3). Every call sends nothing when the same vote is already held, so the S5
 * floor equal to the boot level costs no TCS. A failed send leaves `held` and the recorded
 * levels as they were. */
enum { Sm8750RpmhHeldRails = 1, Sm8750RpmhHeldCn0 = 2, Sm8750RpmhHeldDdr = 4 };

/* One owner at a time (the start sequence, later the DCVS thread); the DRV-2 lock serializes the
 * hardware, not this structure. `drv2` and `res` must outlive the host. */
typedef struct Sm8750RpmhHost {
    const Sm8750RpmhIo *drv2;
    const Sm8750RpmhResources *res;
    uint32_t held;                          /* Sm8750RpmhHeld* voted by us */
    uint32_t mx_hlvl, cx_hlvl;              /* while Sm8750RpmhHeldRails */
    uint32_t ddr_kbps;                      /* while Sm8750RpmhHeldDdr (0 = keepalive minimum) */
    uint32_t sent;                          /* TCS transactions attempted */
    Sm8750RpmhRequest request;              /* last request sent */
    Sm8750RpmhResult last;                  /* its TCS evidence */
} Sm8750RpmhHost;

void Sm8750RpmhHostInit(Sm8750RpmhHost *host, const Sm8750RpmhIo *drv2, const Sm8750RpmhResources *res);
/* S1: mx/cx at the top of their tables (`highest`, pagani-gpu-rails=1) or at LOW_SVS (0); mx
 * first when raising, cx first when lowering. */
int Sm8750RpmhHostRails(Sm8750RpmhHost *host, int highest);
/* S2, after GPU_INIT_REGS: CN0 0x60000001, once. */
int Sm8750RpmhHostCn0(Sm8750RpmhHost *host);
/* S2: DDR boot level (pagani-gpu-ddr, kBps of DT level 11 by default); S5: the floor
 * (pagani-gpu-ddr-floor, = boot level by default, so nothing is sent; 0 = keepalive minimum). */
int Sm8750RpmhHostDdr(Sm8750RpmhHost *host, uint32_t kbps);

#ifdef __cplusplus
}
#endif
#endif

/* Input: references/UniXNU-Adreno830/platform/sm8750/Sm8750SocInfo.h */
/* SPDX-License-Identifier: MIT */
#ifndef SM8750_SOC_INFO_H
#define SM8750_SOC_INFO_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* SoC identity, GPU speed bin and GPU level table of the SM8750 (A830) for board input stage S0.
 *
 * SMEM (reserved region 0x81D00000, 2 MiB) is read the way Linux drivers/soc/qcom/smem.c reads a
 * partitioned SMEM (version 12): the partition table ("$TOC") in the last 4 KiB, the global partition
 * (host0 == host1 == 0xFFFE, "$PRT") it points at, then item 137 (SMEM_HW_SW_BUILD_ID, struct socinfo):
 * first in the uncached list, then, only if it is not there, in the cached list at the partition's end.
 *
 * On PKX110 only [0x1000, 0x9E000) (the global partition) and [0x1FF000, 0x200000) (the partition
 * table) of the window can be read; any other page takes a synchronous external abort. Every access
 * here is an aligned 32-bit read through one guard that refuses, without issuing it, any read outside
 * both the readable pages and the structure being parsed. The SMEM header page (offset 0) is never read:
 * the partition table alone identifies the partitioned layout. The board maps the window Device-nGnRE
 * (kIOMapInhibitCache), or maps just the two readable ranges and dispatches read32 on the offset: a
 * cacheable or write-combined mapping of the whole window would let the CPU prefetch the faulting pages.
 *
 * The speed bin is the qfprom nvmem cell of the GPU node (0x221C8000 + 0x138, bits [8:0]), read as one
 * aligned 32-bit word (Device mapping).
 * The level table follows KGSL adreno_of_get_pwrlevels for the bin match; by default the driver uses
 * only the levels every bin shares, pagani-gpu-speedbin=1 appends the matched bin's faster levels
 * (docs/ARCHITECTURE.md 4.1.3, 4.1.4). */

enum {
    Sm8750SmemBytes = 0x200000,
    Sm8750SmemTocOffset = 0x1ff000,            /* partition table: last 4 KiB */
    Sm8750SmemGlobalStart = 0x1000,            /* readable on PKX110: the global partition */
    Sm8750SmemGlobalEnd = 0x9e000,
    Sm8750SmemSocInfoItem = 137,               /* SMEM_HW_SW_BUILD_ID */
    Sm8750QfpromBytes = 0x1000,
    Sm8750SpeedBinOffset = 0x138,              /* gpu_speed_bin@138: reg <0x138 2>, bits <0 9> */
    Sm8750SpeedBinShift = 0,
    Sm8750SpeedBinBits = 9,
};

/* One mapped window. Offsets are bytes from the window base; read32 is only ever called with an
 * aligned offset the guard accepted. Nonzero return = the access failed (host models). */
typedef struct {
    void *cookie;
    int (*read32)(void *cookie, uint32_t offset, uint32_t *value);
} Sm8750SocInfoIo;

typedef enum {
    Sm8750SocInfoOk,
    Sm8750SocInfoArgument,
    Sm8750SocInfoIoError,
    Sm8750SocInfoOutOfBounds,     /* a read would leave the readable pages or the structure: not issued */
    Sm8750SocInfoNoTable,         /* no "$TOC", unknown version, bad entry count */
    Sm8750SocInfoNoPartition,     /* no global entry in the table */
    Sm8750SocInfoBadPartition,    /* entry or "$PRT" header inconsistent, or more than one global entry */
    Sm8750SocInfoCorrupt,         /* item list: canary, sizes, alignment */
    Sm8750SocInfoMissing,         /* item 137 is not in the global partition */
    Sm8750SocInfoShort,           /* item 137 too small for id and version */
} Sm8750SocInfoStatus;

/* struct socinfo fields (Linux include/linux/soc/qcom/socinfo.h); fmt = major << 16 | minor. */
enum {
    Sm8750SocInfoFmtRaw = 0x2,                 /* raw_id, raw_ver */
    Sm8750SocInfoFmtFeature = 0x10,            /* feature_code, pcode (0.16) */
    Sm8750SocInfoFlagNoFeature = 1u << 0,      /* fmt < 0.16 or the item ends before pcode */
    Sm8750SocInfoFlagUncached = 1u << 1,       /* item found in the uncached list (else cached) */
};

typedef struct {
    uint32_t fmt, id, revision;                /* socinfo fmt, id (618 on PKX110), ver */
    uint32_t raw_id, raw_revision;             /* 0 when fmt < 0.2 */
    uint32_t feature_code, pcode;              /* as stored; 0 when absent */
    uint32_t soc_code;                         /* KGSL adreno_read_soc_code(): pcode << 16 | feature code */
    uint32_t flags;
    uint32_t item_offset, item_bytes;          /* item 137 data, from the SMEM base */
    uint32_t partition_offset, partition_bytes, cacheline;
    uint32_t reads;                            /* 32-bit reads issued */
    uint32_t last_offset;                      /* last offset read or refused */
} Sm8750SocInfo;

/* Fills *info (also on failure, as far as the walk got). */
Sm8750SocInfoStatus Sm8750SocInfoRead(const Sm8750SocInfoIo *smem, Sm8750SocInfo *info);

/* KGSL soc_code: the feature code (0 if above the internal range 0xF1..0x100); for internal SKUs the
 * pcode in bits [31:16]. Pure. */
uint32_t Sm8750SocCode(uint32_t fmt, uint32_t feature_code, uint32_t pcode);

/* One aligned 32-bit read of the qfprom window covering the nvmem cell at offset, then bits
 * [shift, shift + bits) of the cell. PKX110: (0x138, 0, 9). */
Sm8750SocInfoStatus Sm8750SpeedBinRead(const Sm8750SocInfoIo *qfprom, uint32_t offset, unsigned shift, unsigned bits,
                                       uint32_t *bin);

/* ---- GPU level tables ---- */

enum { Sm8750GpuMaxLevels = 16, Sm8750GpuMaxSkus = 4 };

/* One GPU level; the same layout as Adreno830Level (docs/ARCHITECTURE.md 3.5), so the board can hand the
 * generated tables to the driver as they are. */
typedef struct {
    uint32_t khz, vlvl;                        /* qcom,gpu-freq / 1000, qcom,level (RPMh voltage level) */
    uint8_t bus_min, bus, bus_max, reserved;   /* qcom,bus-min / bus-freq / bus-max: DDR table indices */
    uint32_t acd;                              /* qcom,acd-level, 0 = none */
} Sm8750GpuLevel;
#ifdef __cplusplus
static_assert(sizeof(Sm8750GpuLevel) == 16 && offsetof(Sm8750GpuLevel, acd) == 12, "Adreno830Level layout");
#else
_Static_assert(sizeof(Sm8750GpuLevel) == 16 && offsetof(Sm8750GpuLevel, acd) == 12, "Adreno830Level layout");
#endif

enum { Sm8750GpuBinHasSpeed = 1u << 0, Sm8750GpuBinHasSku = 1u << 1 };

/* One qcom,gpu-pwrlevels-N node. */
typedef struct {
    uint32_t flags;                            /* which of qcom,speed-bin / qcom,sku-codes the node has */
    uint32_t speed_bin;
    uint32_t sku[Sm8750GpuMaxSkus];
    uint8_t sku_count;
    uint8_t initial;                           /* qcom,initial-pwrlevel: DT index, 0 = fastest */
    uint8_t count;
    uint8_t reserved;
    const Sm8750GpuLevel *levels;              /* ascending: levels[0] is the slowest */
} Sm8750GpuBin;

typedef struct {
    Sm8750GpuLevel levels[Sm8750GpuMaxLevels]; /* ascending, no two with the same khz and vlvl */
    uint8_t count;
    uint8_t initial;                           /* index into levels; GMU level = index + 1 */
    int8_t bin;                                /* matched bin, -1 = none */
    uint8_t fused;                             /* 1: the matched bin's faster levels are appended */
} Sm8750GpuLevelTable;

/* KGSL adreno_of_get_pwrlevels: index of the first bin whose qcom,speed-bin equals speed_bin, or whose
 * qcom,sku-codes hold 0 or soc_code (a bin with both needs both); -1 if none. */
int Sm8750GpuBinMatch(const Sm8750GpuBin *bins, unsigned count, uint32_t speed_bin, uint32_t soc_code);

/* The ascending prefix on which every bin agrees in khz, vlvl and acd; bus votes are the lowest any bin
 * gives. initial is the slowest level any bin starts at. bin = -1, fused = 0. */
Sm8750SocInfoStatus Sm8750GpuLevelsCommon(const Sm8750GpuBin *bins, unsigned count, Sm8750GpuLevelTable *out);

/* The driver's table (docs/ARCHITECTURE.md 4.1.4): the common table, the matched bin only recorded; with
 * fused != 0 (pagani-gpu-speedbin=1) the matched bin's levels faster than the last common one are appended
 * (a repeated (khz, vlvl) level once). The common levels keep their bus votes and GMU numbering, and the
 * initial level stays the common one; without a matched bin the table is the common one. */
Sm8750SocInfoStatus Sm8750GpuLevelsSelect(const Sm8750GpuBin *bins, unsigned count, uint32_t speed_bin,
                                          uint32_t soc_code, int fused, Sm8750GpuLevelTable *out);

#ifdef __cplusplus
}
#endif
#endif


/* The RPMh vote tables the GMU firmware runs on (ARCHITECTURE 4.7.7, encodings of 4.3.2, levels of 4.1.4), built once at
 * S0 from what cmd-db holds on this phone and the DT-derived board tables, and kept for every later GMU boot (slumber wake,
 * recovery) unchanged:
 *  - the GMU level table: the levels every speed bin shares (pagani-gpu-speedbin=0, the default) or with the matched
 *    bin's faster levels appended (=1); GMU level g = table index + 1, level 0 is "off";
 *  - GX votes (KGSL adreno_rpmh_setup_volt_dependency_tbl): primary gfx.lvl, secondary gmxc.lvl when cmd-db has a
 *    non-dummy one, else mx.lvl; vote = cur_vlvl << 16 | sec_idx << 8 | pri_idx;
 *  - dependency votes (gen8 only, KGSL GEN8_DEP_VOTE_SET): mx index of the target vlvl, no CX dependency (the DT has no
 *    qcom,cx-level), 0xFFFFC000 | mx << 8 | 0xFF; Linux/author form 0x0FFFC000 | ... with pagani-gpu-hfi bit0;
 *    level 0 gets 0xFFFFFFFF;
 *  - CX votes of the GMU itself: {off, 500 MHz at 0x40, 650 MHz at 0x80}, primary cx.lvl, secondary mx.lvl;
 *  - the GMU bandwidth table (HFI BW_VOTE_TBL): one {SH0, MC0, ACV} row per DDR level, encoded by
 *    Sm8750RpmhGmuBwRequest (the GMU-table encoder; the host-vote encoder Sm8750RpmhHostDdrRequest never feeds this
 *    table, 4.3.2), and the CNOC rows {CN0 off, CN0 on};
 *  - the ACD table: bit g of enable_by_level for every GMU level with a qcom,acd-level, values in ascending g.
 * The three tables are also kept as ready HFI messages (header with sequence 0; A830Hfi stamps the sequence).
 * annibale profile (A830Profile.h; kernel-sequences section 14 rows 2 and 25, 15.1 item 1): the GMU level table is the
 * three points annibale runs on, 160/222/342 MHz at vlvl 0x32/0x34/0x38 and DDR index 2/2/3 (K/adreno8_cx.c:117-121),
 * taken from the board's selected table and required to match there exactly; each keeps one DDR index (bus_min = bus =
 * bus_max) and no ACD value, so the HFI perf table has the four entries {off, 160, 222, 342} (24 payload dwords, 5.4) and
 * the ACD table is empty; the initial level is 1 (160 MHz: the first vote is {1, 1, 2}, 6.1); the bandwidth rows always
 * have x = 0 (A830VotesBwNoAb, K/adreno8_hfi.c:442-443). The floor entry (GMU level 0) is the same in both profiles: vote 0,
 * dependency 0xFFFFFFFF, 0 kHz (K/adreno8_cx.c:322-324, adreno8_dep_vote).
 * pagani-gpu-maxlevel != 0 (A830VotesFullTable) keeps the board's whole selected table in the annibale profile as well: the
 * design's levels with their DT bus-min/bus/bus-max and ACD values, the same GX/dependency/CX votes and ACD table (sent only
 * with pagani-gpu-acd=1, as in the design), the 12 DDR rows with annibale's x = 0; the initial level stays the 160 MHz
 * level, so the first vote is still {1, 1, 2}.
 * Pure computation: no hardware access, no allocation, no logging. */

enum : uint32_t {
    A830VotesMaxGx=Adreno830LevelMax+1,     /* GPU levels + off (HFI table format allows 32) */
    A830VotesMaxCx=4,                       /* MAX_CX_LEVELS */
    A830VotesCxLevels=3,                    /* off, 500 MHz, 650 MHz */
    A830VotesMaxDdr=A830_HFI_BW_MAX_LEVELS, /* 16 */
    A830VotesMaxAcd=16,                     /* MAX_ACD_NUM_LEVELS (stride 1 uses data[0..15] of data[32]) */
    A830VotesPerfDwordsMax=3u+2u+3u*A830VotesMaxGx+2u+2u*A830VotesMaxCx,   /* 64: hdr, version, type, two entries */
    A830VotesNoFuse=0xffffffffu,            /* A830VoteInputs::speed_bin when the fuse was not read */
    A830VotesAnnibaleLevels=3,              /* annibale profile: GPU levels 160/222/342 MHz (GMU levels 1..3) */
    A830VotesAnnibaleInitial=1,             /* annibale profile: the first vote's GMU level (160 MHz) */
};

/* Build options. */
enum A830VotesOption : uint32_t {
    A830VotesLinuxDependency=1u<<0,   /* pagani-gpu-hfi bit0: dependency votes 0x0FFFC000|mx<<8|cx (Linux/author) */
    A830VotesBwNoAb=1u<<1,            /* GMU bandwidth rows with x = 0 (KGSL without AB) instead of x = y (Linux a8xx) */
    A830VotesFullTable=1u<<2,         /* pagani-gpu-maxlevel != 0: no annibale narrowing, the board's whole selected table */
};

/* Where a build failed (A830VoteTables::error_step); error_value says which entry. */
enum A830VotesStep : uint32_t {
    A830VotesStepNone,
    A830VotesStepCmdDb,       /* error_value = Sm8750Rpmh status, error_resource = Sm8750RpmhRes* */
    A830VotesStepBins,        /* the board's bins: error_value = bin index (0xff: none usable) */
    A830VotesStepLevels,      /* level selection: error_value = Sm8750SocInfo status, or the table size; annibale profile:
                                 error_value = the annibale level (1..3) the board's table lacks with the same kHz, vlvl
                                 and bus, error_resource = its kHz */
    A830VotesStepCommon,      /* the common prefix disagrees with board.common_level_count: error_value = computed count */
    A830VotesStepGx,          /* no gfx.lvl level >= the vlvl of GMU level error_value (error_resource = vlvl) */
    A830VotesStepCx,          /* no cx.lvl level >= the vlvl of GMU clock error_value */
    A830VotesStepDdr,         /* DDR table: error_value = level (count, unsorted entry, or an encoder failure) */
    A830VotesStepCnoc,        /* CNOC table */
    A830VotesStepAcd,         /* more ACD values than the table holds */
};

struct A830GxVote {uint32_t vote,dep,khz;};   /* HFI opp_gx_desc: ARC vote, dependency vote (the firmware's acdLvl), kHz */
struct A830CxVote {uint32_t vote,khz;};       /* HFI opp_desc */

/* Runtime inputs of the level selection, read at S0. */
struct A830VoteInputs {
    uint32_t speed_bin;       /* qfprom gpu_speed_bin (bits [8:0]); A830VotesNoFuse: not read, no bin matches */
    uint32_t soc_code;        /* Sm8750SocCode() of the SMEM socinfo (KGSL adreno_read_soc_code) */
    uint32_t fused;           /* pagani-gpu-speedbin: append the matched bin's faster levels */
    uint32_t options;         /* A830VotesOption */
};

struct A830VoteTables {
    /* GMU level table (4.1.4), ascending: GMU level g = index + 1. */
    Adreno830Level level[Adreno830LevelMax];
    uint8_t levels;           /* GPU levels; GMU levels 1..levels (annibale profile: 3, or the board's with A830VotesFullTable) */
    uint8_t initial;          /* initial GMU level (2 = 222 MHz on PKX110; annibale profile: 1 = 160 MHz, also full-table) */
    int8_t bin;               /* matched speed-bin group, -1 none */
    uint8_t fused;            /* 1: the matched bin's faster levels were appended (annibale profile: always 0) */
    uint32_t options;         /* A830VotesOption used (annibale profile: with A830VotesBwNoAb) */
    /* Vote tables, index = GMU level (0 = off). */
    A830GxVote gx[A830VotesMaxGx];
    A830CxVote cx[A830VotesMaxCx];
    uint8_t gx_count;         /* levels + 1 */
    uint8_t cx_count;         /* 3 */
    uint8_t ddr_levels;       /* bandwidth levels (12) */
    uint8_t acd_levels;       /* levels with an ACD value (8 for the common table); 0: the ACD table is never sent */
    uint32_t acd_mask;        /* enable_by_level (0x0FF0 for the common table) */
    uint32_t ddr_kbps[A830VotesMaxDdr];
    uint32_t gx_secondary;    /* Sm8750RpmhResGmxc or Sm8750RpmhResMx: the GX vote's secondary rail */
    uint32_t bw_wait_mask;    /* the DDR commit bits (BW table ddr_wait_bitmask) */
    /* Ready HFI messages; word 0 is the header with sequence 0. */
    uint32_t perf[A830VotesPerfDwordsMax];        /* H2F_MSG_TABLE, HFI_TABLE_GPU_PERF: 49 dwords for 11 levels */
    uint8_t perf_dwords;
    uint32_t bw[A830_HFI_BW_TABLE_DWORDS];        /* H2F_MSG_BW_VOTE_TBL, 160 dwords */
    uint32_t acd[A830_HFI_ACD_TABLE_DWORDS];      /* H2F_MSG_ACD_TBL, 37 dwords */
    /* Failure detail (A830VotesStep). */
    uint32_t error_step,error_value,error_resource;
};

/* Dword layout of the HFI messages (the firmware's structures, ARCHITECTURE 4.7.6): the hfi_bwtable_cmd field indexes and
 * the ACD table's version/stride values (KGSL gen8_gmu_acd_probe), from A830Regs.h section 21. */
enum : uint32_t {
    A830BwLevelNum=A830_HFI_BW_LEVEL_NUM,A830BwCnocCmds=A830_HFI_BW_CNOC_CMDS,A830BwDdrCmds=A830_HFI_BW_DDR_CMDS,
    A830BwCnocWait=A830_HFI_BW_CNOC_WAIT,A830BwDdrWait=A830_HFI_BW_DDR_WAIT,   /* dword indexes, header = 0 */
    A830BwCnocAddrs=A830_HFI_BW_CNOC_ADDRS,                    /* [6] */
    A830BwCnocData=A830_HFI_BW_CNOC_DATA,                      /* [2][6] */
    A830BwDdrAddrs=A830_HFI_BW_DDR_ADDRS,                      /* [8] */
    A830BwDdrData=A830_HFI_BW_DDR_DATA,                        /* [16][8] */
    A830AcdVersion=A830_HFI_ACD_VERSION_IDX,A830AcdEnableByLevel=A830_HFI_ACD_ENABLE_IDX,A830AcdStride=A830_HFI_ACD_STRIDE_IDX,
    A830AcdNumLevels=A830_HFI_ACD_LEVELS_IDX,A830AcdData=A830_HFI_ACD_DATA_IDX,
    A830AcdTableVersion=A830_HFI_ACD_TABLE_VERSION,A830AcdTableStride=A830_HFI_ACD_TABLE_STRIDE,
};
static_assert(A830BwDdrData+A830_HFI_BW_MAX_LEVELS*A830_HFI_BW_MAX_DDR_CMDS==A830_HFI_BW_TABLE_DWORDS,"160-dword BW table");
static_assert(A830AcdData+2*A830VotesMaxAcd==A830_HFI_ACD_TABLE_DWORDS,"37-dword ACD table");
static_assert(A830VotesPerfDwordsMax<=255,"one HFI message");

class A830Votes {
public:
    /* Design entry point (IMPLEMENTATION_PLAN M3): parse cmd-db, select the levels without fuse data (the common table;
     * a pagani-gpu-speedbin=1 needs the fuse, see the next form), options from the board knobs (pagani-gpu-hfi bit0). */
    static IOReturn build(const Sm8750CmdDb &db,const Adreno830Board &board,A830VoteTables *out);
    /* S0: with the fuse and the SoC code it read. */
    static IOReturn build(const Sm8750CmdDb &db,const Adreno830Board &board,const A830VoteInputs &inputs,
                          A830VoteTables *out);
    /* S0, from what the orchestrator already parsed and selected (one cmd-db parse, one level table for the whole boot).
     * Every build goes through here; the annibale profile narrows `levels` to annibale's three points here, unless
     * options has A830VotesFullTable (pagani-gpu-maxlevel). */
    static IOReturn build(const Sm8750RpmhResources &res,const Adreno830Board &board,const Sm8750GpuLevelTable &levels,
                          uint32_t options,A830VoteTables *out);

    /* M1 level-table selection (4.1.3/4.1.4): the board's six bins through Sm8750GpuLevelsSelect (KGSL bin match), checked
     * against board.common_level_count. Fills level/levels/initial/bin/fused of out only (the board's table in both
     * profiles: the annibale narrowing belongs to build). */
    static IOReturn selectLevels(const Adreno830Board &board,const A830VoteInputs &inputs,A830VoteTables *out);
    /* The inputs the board's knobs and S0's reads give: pagani-gpu-speedbin, pagani-gpu-hfi bit0, pagani-gpu-maxlevel
     * (A830VotesFullTable); speedBin is A830VotesNoFuse when the qfprom read failed. */
    static A830VoteInputs inputsFor(const Adreno830Board &board,uint32_t speedBin,uint32_t socCode);
    /* The board's bins in Sm8750SocInfo form (a bin with sku codes matches by SKU, a bin without by speed bin). Returns the
     * number of usable bins copied (bins with no level table are left out and end the list). */
    static unsigned boardBins(const Adreno830Board &board,Sm8750GpuBin bins[Adreno830BinCount]);

    /* KGSL adreno_rpmh_setup_volt_dependency_tbl for one vlvl: kIOReturnBadArgument when no primary level reaches it. */
    static IOReturn arcVote(const Sm8750RpmhArc &primary,const Sm8750RpmhArc &secondary,uint32_t vlvl,uint32_t *vote);
    /* KGSL GEN8_DEP_VOTE_SET (or the Linux form): mx index of the first mx level >= vlvl, the last one when none is. */
    static uint32_t dependencyVote(const Sm8750RpmhArc &mx,uint32_t vlvl,bool linuxForm);
    /* The GX secondary rail: gmxc.lvl when present and not a dummy, else mx.lvl. */
    static const Sm8750RpmhArc &gxSecondary(const Sm8750RpmhResources &res);
    /* One GMU bandwidth row {SH0, MC0, ACV} through Sm8750RpmhGmuBwRequest; *wait = the commit bits. */
    static IOReturn bwRow(const Sm8750RpmhResources &res,uint32_t kbps,uint32_t options,uint32_t data[3],uint32_t *wait);

    /* GX_BW_PERF_VOTE / PREPARE_SLUMBER bw word (4.16): bus | 0xFFFF0000 without AB; with AB (the GMU answered
     * GET_VALUE(GMU_AB_VOTE) == 1) bus | 1 << 8 | quantized << 16, quantized = ab_kBps * 65536 / (top_kBps * 4) clamped to
     * [1, 0xFFFE] (KGSL adreno_gmu_bus_ab_quantize, num_ddr_channels 4). bus 0xFF means "unchanged". annibale profile:
     * without AB the bus alone (its votes are {1, level, bus}, K/adreno8_hfi.c:553,658; section 14 row 24). */
    static uint32_t bwWord(uint8_t bus,bool abSupported,uint32_t abKbps,uint32_t topKbps);
    static uint32_t abQuantize(uint32_t abKbps,uint32_t topKbps);

    /* kBps of DDR level `level` (0 above the table): the host DDR votes of S2/S5 and the floor (4.3.3). */
    static uint32_t ddrKbps(const A830VoteTables &tables,unsigned level);
    /* GMU level of a frequency: the slowest level at or above mhz (DCVS bounds, pagani-gpu-dcvs-min/max), 0 if none. */
    static uint8_t levelAtOrAbove(const A830VoteTables &tables,uint32_t mhz);
    /* GMU level of a frequency: the fastest level at or below mhz, 0 if none. */
    static uint8_t levelAtOrBelow(const A830VoteTables &tables,uint32_t mhz);

    /* S0 diagnostic page words of Adreno830Status.h (aux[1]: ARC level counts gfx|mx<<8|cx<<16|gmxc<<24, 0xff = absent;
     * aux[2]/aux[3]: SH0/MC0 unit | width << 32; aux[4]: ACV vcd | CN0 vcd << 8). Returns the aux[0] valid bits to OR in
     * (A830S0Arc | A830S0Bcm once both parsed). */
    static uint64_t statusAux(const Sm8750RpmhResources &res,uint64_t aux[6]);
};

#endif

/* Already included: A830Profile.h */
/* Input: references/UniXNU-Adreno830/Adreno830Status.h */
/* SPDX-License-Identifier: MIT */
#ifndef ADRENO830_STATUS_H
#define ADRENO830_STATUS_H
#include <IOKit/IOTypes.h>
#include <stddef.h>
#include <stdint.h>

/* The A830 status block (ARCHITECTURE 8.2): a fixed-layout global the driver only stores into. Nothing here logs or
 * formats on a hot path: the stages write fields, adreno830_status_publish() lays the overlay rows out when a stage
 * starts, ends, stops or fails (and the DCVS thread once a second), and hands them to the boot overlay (BootProgress)
 * and the registry property only when their text changed. */
enum A830Stage : uint8_t {A830SInputs,A830SPower,A830SSecureCx,A830SSmmu,A830SFirmware,A830SGmu,
                          A830SCp,A830SZap,A830SFence,A830SMetal,A830SDcvs,A830StageCount,A830SRunning=15};
enum A830State : uint8_t {A830Idle,A830Busy,A830Done,A830Failed,A830Stopped,A830Lost,A830Recovering,A830Slumber};
/* Reason codes (ARCHITECTURE 8.3), shown as r<n>. */
enum A830Reason : uint16_t {
    A830ReasonNone,A830ReasonArgument,A830ReasonFirmware,A830ReasonSocInfo,A830ReasonCmdDb,A830ReasonTimeout,
    A830ReasonUnexpectedState,A830ReasonReadback,A830ReasonSmc,A830ReasonRpmh,A830ReasonSmmuRoute,A830ReasonSmmuFault,
    A830ReasonNoMemory,A830ReasonGmuNmi,A830ReasonGmuFault,A830ReasonHfiStatus,A830ReasonF2hError,A830ReasonCpFault,
    A830ReasonHang,A830ReasonIrqWiring,A830ReasonPublish,A830ReasonStopped,
    A830ReasonGmuHostResource,   /* 22: the GMU asked for a host resource (F2H MEM_ALLOC / CNTR_REGISTER), unsupported in RB mode */
    A830ReasonIrqStorm,          /* 23: an interrupt was turned off by the storm guard (run-time event, see irq_off) */
    A830ReasonUnsupported,       /* 24: a boot argument asks for what this build does not have (pagani-gpu-hwsched=1) */
    A830ReasonCount
};
enum : uint32_t {Adreno830StatusMagic=0x41383330 /* 'A830' */,Adreno830StatusVersion=1};
enum : unsigned {Adreno830StatusRows=4,Adreno830StatusRowBytes=68,Adreno830StatusRowMax=66};   /* 1216 px / 18 px = 67 cells */
/* irq_off bits (8.2) and sticky[] indices. */
enum : uint32_t {
    A830IrqOffGpu=1u<<0,A830IrqOffHfi=1u<<1,A830IrqOffGmu=1u<<2,A830IrqOffSmmuCb0=1u<<3,A830IrqOffSmmuCb2=1u<<4,
    A830IrqOffCxHost=1u<<5,A830IrqOffScmWaitq=1u<<6,
};
enum : unsigned {A830StickySmmuGfsr,A830StickyCb0Fsr,A830StickyCb2Fsr,A830StickyGmuAo};
/* qmp (8.2). */
enum : uint8_t {A830QmpNotRun,A830QmpDone,A830QmpTimeout,A830QmpRefused};

/* ---- Diagnostic pages (rows 1-3 with pagani-gpu-status=2): the aux words of each stage (8.4). ----
 * A stage writes its own words; adreno830_status_begin() clears aux when the next stage shows another page. Values
 * that are not known yet print as "-" where a valid bit exists. */
/* S0 page. aux[0]: the valid bits below. aux[1]: ARC level counts, one byte each: gfx, mx, cx, gmxc (0xff = absent in
 * cmd-db). aux[2], aux[3]: BCM SH0 and MC0 as unit | width << 32. aux[4]: ACV vcd | CN0 vcd << 8. */
enum : uint64_t {
    A830S0SocId=1u<<0,A830S0FeatureCode=1u<<1,A830S0SpeedBin=1u<<2,
    A830S0FirmwareChecked=1u<<3,A830S0FirmwareOk=1u<<4,A830S0Arc=1u<<5,A830S0Bcm=1u<<6,
};
/* S1/S2 page ("PWR", "SCM", "TCS"):
 *   aux[0] Sm8750GpuPowerTrace step | block << 8 | offset << 32      aux[1] its value | GPU_CC_PLL0 MODE << 32
 *   aux[2] GPU_INIT_REGS x0 (64 bits)                                 aux[3] its x1 (low 32) | SMC instructions << 32
 *   aux[4] SW_FUSE_VALUE | SW_FUSE_FREQ_LIMIT_STATUS << 32
 *   aux[5] the last TCS transaction: A830StatusTcs() packing
 *   valid bits in the top byte of aux[5] say which of the three groups was recorded (A830S1Power, A830S1Scm, A830S1Tcs). */
enum : uint64_t {A830S1Power=1ull<<61,A830S1Scm=1ull<<62,A830S1Tcs=1ull<<63};
static __attribute__((unused)) inline uint64_t A830StatusTcs(uint32_t slot,uint32_t status,uint32_t cmd0,uint32_t cmd1,uint32_t cmd2)
{
    return (uint64_t)(slot&0xf)|(uint64_t)(status&0xf)<<4|(uint64_t)(cmd0&0x1ffff)<<8|(uint64_t)(cmd1&0x1ffff)<<25|
           (uint64_t)(cmd2&0x1ffff)<<42;
}
/* S3 page ("SMMU ID", "ACR", "CB0"): aux[0] IDR0 | IDR1 << 32, aux[1] IDR2 | sCR0 << 32, aux[2] sACR | sGFSR << 32,
 * aux[3] S2CR of the GPU slot | (slots gpu | lpac << 8 | gmu << 16) << 32 | the CP_SMMU_APERTURE outcome (A830StatusAperture,
 * bits 56-58) (A830Smmu::fillStatus), aux[4] CB0 SCTLR | ACTLR << 32, aux[5] CB2 SCTLR | ACTLR << 32. The FSRs shown are
 * sticky[A830StickyCb0Fsr/Cb2Fsr], the faults smmu_faults. The ACR row ends with " AP<state>" once fillStatus recorded the
 * aperture (0 not run yet, 1 granted, 2 refused: A830Smmu::apertureState, M14 P0). */
enum : unsigned {A830StatusApertureShift=56};
static __attribute__((unused)) inline uint64_t A830StatusAperture(uint32_t state)
{
    return (uint64_t(state<3?state:3)|4u)<<A830StatusApertureShift;   /* bit 58: recorded */
}
/* S4 page ("CXT", "GMU", "SQE"): aux[0] the CX always-on counter written, aux[1] the measured skew in ticks,
 * aux[2] GMU blocks | DDR bytes << 32, aux[3] SQE bytes | AQE bytes << 32, aux[4] TCM bytes. */
/* S5 page ("GMU FW", "HFI", "OOB"): aux[0] core version | HFI version << 32, aux[1] CM3_FW_INIT_RESULT | init ms (16 bits,
 * saturating) << 32 | TCM words read back (16 bits, saturating) << 48, aux[2] HFI status M1 | M2 << 16 | M6 << 32 | M8 << 48,
 * aux[3] M9 | M5 << 16 | OOB ack us << 32, aux[4] GFX_PWR_CLK_STATUS | RPMH_POWER_STATE << 32,
 * aux[5] RSC_STATUS0_DRV0 at the cold boot | GMU2HOST_INTR_INFO << 32. The AO status shown is sticky[A830StickyGmuAo]; GENERAL_11
 * is gmu_general11 and the late HFI drain hfi_late (both global, below). The annibale fields (TCM words, GENERAL_11, RSC status)
 * show only once S0 accepted the annibale profile: the design profile does not read them.
 * HFI statuses are 16 bits; A830HfiNotSent marks a message not sent (or not answered). */
enum : uint16_t {A830HfiNotSent=0xffff};
/* hfi_late: the annibale profile's late HFI drain (A830Hfi::drainLate, field-notes 9-1), counted since the boot: drains |
 * messages found << 8 | late ACKs << 16 | late F2H_MSG_ERR << 24, each byte saturating at 255. Written before the failure of
 * S5 (a failed HFI command drains itself), S6-S8 (the orchestrator drains first) and a hang verdict is published; shown as
 * "L<messages>/<acks>/<errors>" on the S5, S6/S7 and S8 pages once a drain ran. */
static __attribute__((unused)) inline uint32_t A830StatusLate(uint32_t drains,uint32_t messages,uint32_t acks,uint32_t errors)
{
    return (drains<255?drains:255)|(messages<255?messages:255)<<8|(acks<255?acks:255)<<16|(errors<255?errors:255)<<24;
}
/* S6/S7 page ("CP", "SQE", "ZAP"): aux[0] CP_RB_RPTR | CP_RB_WPTR << 32, aux[1] RBBM_STATUS | CP_HW_FAULT << 32,
 * aux[2] SQE PC BR | BV << 32, aux[3] CP_PROTECT_STATUS | GMU_RBBM_INT_UNMASKED_STATUS << 32 (A830Cp::dumpStall),
 * aux[4] ZAP x0 of the deciding SMC (64 bits), aux[5] its x1[31:0] | step << 32 | WAITQ sleeps (<= 255) << 40 |
 * SMC instructions (<= 0xffff) << 48 (A830Zap::noteStatus). The ZAP row ends with the late HFI drain (hfi_late) once one ran. */
/* S8 page ("IRQ 332", "COH", "TS"): aux[0] GIC readback | wake us << 32, aux[1] 332 count, aux[2] coherence results
 * (2 bits each: V4, V9a, V9b, V9c from bit 0; A830Coh*), aux[3] CP always-on counter, aux[4] GMU AO counter,
 * aux[5] scratch readback | self-test fence << 32. The COH row ends with the late HFI drain (hfi_late) once one ran. */
enum : uint8_t {A830CohNotRun,A830CohPass,A830CohFail};
/* S9 page: aux[0] native_adreno_publish | publishMetal << 32 (IOReturns), aux[1] publishMetal step | IOGPUFamily load
 * result << 32; generic layout. */
/* S10 and run page ("DCVS", "MEM", "IRQ"): aux[0] DCVS min MHz | max MHz << 16 | first level shown << 32 | level count
 * << 40 | the performance knobs << 48 (A830StatusKnobs: pagani-gpu-maxlevel bits 48-55, pagani-gpu-irq bit 56); aux[1..3]
 * residency per level in permille, 10 bits each, six per word (level i: aux[1 + i / 6] bits (i % 6) * 10; at most 16 levels,
 * aux[3] bits 40-50 hold the design profile's thermal loop, A830StatusThermal below); aux[4] pool
 * MiB | pool MiB in use << 16 | coherence level << 32 | GPU VM objects (15 bits) << 34 | MiB mapped in the GPU VM (15 bits,
 * adreno830_status_vm; the MEM row ends with " vm <MiB>" once it is not 0, then with the GPU clients the DCVS thread stored,
 * Adreno830StatusClients below) << 49; aux[5] the slumber row (seconds | wakes << 24 | last wake
 * ms << 48). Row 3 uses the run-time counters and, once the DCVS thread stored one, the ring's queue period
 * (Adreno830StatusQueue below, kept outside the block). The RUN row (row 0) ends with " m<maxlevel>" and " i<1|0>" after the
 * profile when those knobs are set (i1: 332 live, i0: given but polled, irq_off bit 0), each only when it fits whole, then
 * " <t>C", the hottest GPU sensor in whole degrees (aux[0] bits 57-63, A830StatusTemp; 0 = no valid reading yet). */
enum : unsigned {A830StatusKnobsShift=48,A830StatusTempShift=57};
static __attribute__((unused)) inline uint64_t A830StatusKnobs(uint32_t maxlevel,uint32_t irq)
{
    return ((uint64_t)(maxlevel<255?maxlevel:255)|(uint64_t)(irq?1:0)<<8)<<A830StatusKnobsShift;
}
static __attribute__((unused)) inline uint64_t A830StatusTemp(int32_t deci)
{
    const int32_t celsius=deci>0?(deci+5)/10:0;
    return (uint64_t)(celsius<127?celsius:127)<<A830StatusTempShift;
}
/* The design profile's thermal loop (A830Dcvs, ARCHITECTURE 4.16) in the run page's aux[3] bits 40-50 (the residency of levels
 * 12-15 uses bits 0-39, so the run page shows at most 16 levels): the target in whole degrees C (bits 40-46, 0 = none: the
 * field is left out), the trend of the filtered reading (bits 47-48, A830StatusTrend*) and A830StatusThermalEmergency (bit 49).
 * The DCVS row shows it after the ceiling: "DCVS <min>-<max> T<target><?|=|+|->[!] t<residency>" ('?' no usable reading, '='
 * steady, '+' rising, '-' falling, '!' the 105 C emergency). */
enum : unsigned {A830StatusThermalShift=40};
enum : uint32_t {A830StatusTrendNone,A830StatusTrendSteady,A830StatusTrendRising,A830StatusTrendFalling};
enum : uint32_t {A830StatusThermalEmergency=1u<<0};
static __attribute__((unused)) inline uint64_t A830StatusThermal(int32_t target_deci,uint32_t trend,uint32_t flags)
{
    const int32_t celsius=target_deci>0?(target_deci+5)/10:0;
    return ((uint64_t)(celsius<127?celsius:127)|(uint64_t)(trend&3)<<7|(uint64_t)(flags&1)<<9)<<A830StatusThermalShift;
}
/* The one ring's queue over the last status period (A830Fence's queue meter, ARCHITECTURE 4.13.5): every kernel and framed
 * submission is stamped right before the barrier and WPTR write that hand it to the CP, every completion measured when the
 * fence interrupt's top half (or, while the waits poll, a waiter or the DCVS thread) first sees its seqno in memptrs. The
 * DCVS thread stores one period a second (adreno830_status_queue); it is not part of the 576-byte block, only of rows 2 and 3
 * of the run page: row 3 ends with " | q <avg>/<max>ms d<depth> s<slow>[ sw<contexts>]" (" | q~..." polled, " | q -" idle,
 * "-/-" when nothing completed; sw only when it fits whole), the MEM row (row 2) shows " fw<fw max>ms/<fw over 4 ms>" before its
 * client figures while external work delayed a render-server job (fw max not 0). The job attribution (preemption phase 0,
 * ARCHITECTURE 4.17): a job's service time runs from the later of its stamp and the previous completion to its own; fw is,
 * for a render-server job, the service time of the external jobs still in the ring when it was stamped, without what the
 * oldest of them had run by then. The ramoops meter line (adreno830_status_meter) has every figure. */
struct Adreno830StatusQueue {
    uint32_t submitted;       /* submissions handed to the CP in the period */
    uint32_t completed;       /* completions measured in the period (their stamp was found) */
    uint32_t missed;          /* completions without their stamp (more than A830FenceQueueStamps in flight): in no field below */
    uint32_t avg_us,max_us;   /* stamp to completion seen, over the measured completions */
    uint32_t slow;            /* measured completions that took longer than 16 ms */
    uint32_t depth;           /* the deepest ring a submission saw: its seqno - the completed fence (1: nothing ahead of it) */
    uint32_t polled;          /* 1: completions were seen without the fence interrupt (waits poll): avg/max and rs are upper bounds,
                                 fw and n4 may be low (ARCHITECTURE 4.13.5) */
    uint32_t rs_jobs;         /* render-server (backboardd) completions measured */
    uint32_t rs_avg_us,rs_max_us;      /* their service time */
    uint32_t fw_jobs;         /* of them, those whose external time ahead (fw) is known */
    uint32_t fw_avg_us,fw_max_us;      /* that time */
    uint32_t fw_over4;        /* fw above 4 ms (n4) */
    uint32_t ext_jobs;        /* completions of other processes' jobs measured */
    uint32_t ext_busy_us;     /* their service time in total */
    uint32_t contexts;        /* submissions that entered a new context (a client switch, the first after a reset) */
    uint32_t ext_max_us;      /* the longest service time of those jobs of other processes */
};
/* The calls into the GPU connections since the last tick (the call meter, NativeAdrenoMeter.h, pagani-gpu-kopt bit 4; only the ramoops
 * meter line shows them, ARCHITECTURE 8.8): the longest call of each kind as its caller saw it (every wait inside it included), the
 * longest wait for each lock (0 while every lock was free; the VM's needs pagani-gpu-kopt bit 5 too), the maps of imports and those
 * that took preflight's alias pass with their time, the time of the VM's table transactions (bit 5), the zero fill of pooled BOs, the
 * contiguous attempts of BOs outside the pool and how many BOs went there at all (above 128 KiB they make no attempt: scattered pages). */
enum : unsigned {Adreno830CallAlloc,Adreno830CallMap,Adreno830CallFree,Adreno830CallImport,Adreno830CallSubmit,Adreno830CallKinds};
enum : unsigned {Adreno830WaitConnection,Adreno830WaitRing,Adreno830WaitMemory,Adreno830WaitVm,Adreno830WaitKinds};
/* The classes the per-second line counts a connection's calls by (NativeAdrenoCallClassOf, NativeAdrenoMeter.h): the five kinds above,
 * WaitFence, the CPU maps and unmaps, everything else (timestamps, status, metadata, queues). */
enum : unsigned {Adreno830ClassAlloc,Adreno830ClassMap,Adreno830ClassFree,Adreno830ClassImport,Adreno830ClassSubmit,Adreno830ClassWait,
                 Adreno830ClassCpu,Adreno830ClassOther,Adreno830CallClasses};
struct Adreno830StatusCalls {
    uint32_t max_us[Adreno830CallKinds];
    uint32_t wait_us[Adreno830WaitKinds];
    uint32_t import_maps,shared_maps,shared_us;
    uint32_t map_us,unmap_us;
    uint32_t zero_kib,zero_us;
    uint32_t contig_tries,contig_fails,outside_bos;
    uint32_t fence_us;        /* the longest WaitFence as its caller saw it (the per-second line only) */
};
/* The GPU clients as the publish shell counts them once a second (native_adreno_client_tick, ARCHITECTURE 8.4). Not part of the
 * 576-byte block: laid out at the end of the run page's MEM row as " sc<MiB>" (own BOs of every client outside the BO pool:
 * contiguous or scattered fallbacks, which wire ordinary memory, change page attributes page by page and take one GPU span per
 * page; left out while 0) and " <name>:<MiB>" (the client holding the most GPU memory, own BOs and imports, with its process name
 * cut to the room left; "~" before it: a closed connection whose objects are still held, an orphan). */
struct Adreno830StatusClients {
    char top[20];             /* process name of the client holding the most GPU memory (NUL terminated; "" none) */
    uint32_t top_mib;         /* its own BOs (pool and fallbacks) and imports, MiB rounded up */
    uint32_t top_import_mib;  /* of which imports */
    uint32_t top_orphan;      /* 1: it is an orphan (its connection closed while objects could not be released yet) */
    uint32_t fallback_mib;    /* own BOs of every client and orphan outside the BO pool, MiB rounded up */
    uint32_t clients,orphans; /* live GPU connections, orphaned cores */
    /* Slot pressure and page-fault attribution since the boot (M14 P0; only the ramoops meter line shows them): the most live
     * connections at once, opens refused for want of a free slot, BoMaps refused outside their window, BoMaps refused for the
     * render server's reserve of the shared VM (its mapping records, its table ranges: raising one does nothing for the other), and the
     * CB0 page faults by how the jobs in flight compared with the FAR window,
     * whose connection is the one charged (alike; apart: one other connection alone in flight or FAR in no window; undecided:
     * nothing or several in flight; polled: no fences at the fault). */
    uint32_t peak_clients,slot_refusals,window_overflows,reserve_objects,reserve_spans;
    uint32_t faults_alike,faults_apart,faults_undecided,faults_polled;
    Adreno830StatusCalls calls;   /* since the last tick: adreno830_status_clients folds it into the meter line's window */
    /* Calls into the driver since the last tick (the per-second line, ARCHITECTURE 8.8): all of them, a closed connection's included,
     * and the live connection with the most: its process name, its count and its calls by class. */
    uint32_t second_calls,second_top_calls;
    char second_top[20];
    uint32_t second_classes[Adreno830CallClasses];
};

/* The render server's frontend since the last per-second line (2026-11-01, tunnel method NativeAdrenoFrontendMethod, ARCHITECTURE 8.8; the
 * eight words of AdrenoMetal's FrontendSecond.h): what it did on the CPU that the GPU's figures cannot show. Pipeline states made and their
 * wall time, VkPipeline makings (at draws) and theirs, the surface cleans at commits; of each the sum and the longest single one, microseconds. */
struct Adreno830StatusFrontend {
    uint32_t states,state_us,state_max_us;
    uint32_t makings,making_us,making_max_us;
    uint32_t clean_us,clean_max_us;
};

struct Adreno830Status {
    uint32_t magic;                 /* Adreno830StatusMagic */
    uint16_t version,bytes;         /* Adreno830StatusVersion, sizeof */
    uint8_t stage,state;            /* A830Stage, A830State */
    uint16_t step;                  /* step within the stage (ARCHITECTURE 8.3) */
    uint16_t reason,attempts;       /* A830Reason; GMU cold-boot attempts */
    uint32_t ioreturn;
    uint32_t hfi_late;              /* annibale: the late HFI drain, A830StatusLate() packing (was reserved0) */
    uint64_t reg,value,expect;      /* last physical address (or SMC function, HFI header) touched, value read, value expected */
    uint64_t aux[6];                /* stage specific, see the page layouts */
    uint32_t stage_us[A830StageCount],boot_ms;   /* time per stage, total (after a recovery: of the latest restart) */
    uint32_t seq;                   /* +1 whenever the rows change; the overlay redraws on it */
    uint32_t soc_id,feature_code,speed_bin,smmu_slots;
    uint32_t irq_off;               /* interrupts not wired or turned off by the storm guard: A830IrqOff* */
    uint32_t sticky[4];             /* record only, last non-zero: sGFSR, CB0 FSR, CB2 FSR, GMU AO status */
    uint8_t qmp,coh_limit;          /* QMP: 0 not run, 1 done, 2 timeout, 3 refused; coherence ceiling 0/1/2 */
    uint8_t profile,profile_set;    /* pagani-gpu-profile in effect (A830Profile.h), valid once S0 accepted it (profile_set 1) */
    uint32_t gmu_general11;         /* annibale: GENERAL_11 (0x3D7E72C) the last cold boot read before B6, 0 in RB mode (was
                                       reserved1, the padding before the 64-bit counters) */
    /* run-time counters (relaxed atomic adds from IRQ, submit and DCVS paths) */
    uint64_t submits,retired,irqs,fence_irqs,waits,wait_timeouts,late_wakeups;
    uint32_t faults,smmu_faults,gmu_faults,hangs,recoveries,hfi_errors,wptr_retries,underruns;
    uint32_t mhz,busy_permille,gmu_level,bus_level,votes,vote_failures;
    char rows[Adreno830StatusRows][Adreno830StatusRowBytes];   /* laid out rows: row 0 always, rows 1-3 the diagnostic page */
};
static_assert(offsetof(Adreno830Status,hfi_late)==20 && offsetof(Adreno830Status,reg)==24 &&
              offsetof(Adreno830Status,stage_us)==96 && offsetof(Adreno830Status,irq_off)==164 &&
              offsetof(Adreno830Status,qmp)==184 && offsetof(Adreno830Status,gmu_general11)==188 &&
              offsetof(Adreno830Status,submits)==192 && offsetof(Adreno830Status,rows)==304 &&
              sizeof(Adreno830Status)==576,"Adreno830Status layout is read by the plugin and host tools");

#ifdef __cplusplus
extern "C" {
#endif
extern Adreno830Status adreno830_status;
/* The overlay hooks of PD/drivers/BootProgress; this repository links weak empty defaults. */
void boot_progress_gpu_rows(const char (*rows)[Adreno830StatusRowBytes],unsigned count);
void boot_progress_display_status(const char *detail,uint64_t value);
/* BootProgress's persistent log (RamoopsLog.c, pagani-ramoops=1; PeripheralStatus.h): one line into the Android ramoops
 * region, in DRAM when the call returns; interrupt safe; a no-op while the log is off. The bring-up register trace
 * (A830Trace.h) writes through it only while boot_progress_trace_enabled() says the log runs. Weak defaults here: no line,
 * log off. */
void boot_progress_trace(const char *text);
int boot_progress_trace_enabled(void);
/* Hooks of NativeAdrenoPublish.cpp (weak empty defaults here): the registry property Adreno830Status of the published
 * service, refreshed whenever the rows change (a no-op until S9 published it), and the user-space report page of
 * pagani-gpu-status=3 (the plugin's two latest report rows and the client summary; returns the rows filled, 0..3). */
void native_adreno_publish_status(const Adreno830Status *status);
unsigned native_adreno_report_rows(char rows[3][Adreno830StatusRowBytes]);
/* Once a second from the DCVS thread (the orchestrator's memory row), thread context: the publish shell retries the teardown of
 * orphaned cores while the GPU is awake and fills *clients (Adreno830StatusClients); returns 1, or 0 before S9 published the shell
 * (the weak default here: no client figures). */
unsigned native_adreno_client_tick(Adreno830StatusClients *clients);
#ifdef __cplusplus
}
#endif

/* Overlay mode = pagani-gpu-status: 0 never hand rows over, 1 row 0 only, 2 row 0 plus the diagnostic page, 3 row 0 plus
 * the user-space report page (the diagnostic page while the plugin has reported nothing). */
void adreno830_status_mode(unsigned mode);
unsigned adreno830_status_current_mode(void);
/* pagani-diag (S0, before anything logs): adreno830_status_diag_lines() is what the run-time lines of the test images ask, the per-second
 * line, the slot refusal and the first address past 4 GiB (ARCHITECTURE 8.8, 6.2): the switch, a diagnostic page and BootProgress's log
 * running. Without the switch they stay out of the 32 KiB events ring, whose one-time lines a loop image without the UFS log still needs. */
void adreno830_status_diag(bool on);
bool adreno830_status_current_diag(void);
bool adreno830_status_diag_lines(void);
/* Back to Idle with zeroed fields (kept: magic, version, bytes, the mode, seq); the start of a boot. */
void adreno830_status_reset(void);
void adreno830_status_begin(uint8_t stage);
void adreno830_status_step(uint16_t step);                        /* store only; no publish */
void adreno830_status_end(uint8_t stage,uint32_t elapsed_us);
void adreno830_status_stop(uint8_t stage,uint16_t reason);        /* A830ReasonStopped for pagani-gpu-stop */
void adreno830_status_fail(uint8_t stage,uint16_t step,uint16_t reason,IOReturn ior,uint64_t reg,uint64_t value,uint64_t expect);
/* Run time (thread context only: they publish). Running: S10 done ("GPU RUN ..."). Lost: a global device loss of
 * ARCHITECTURE 4.13.4 ("GPU LOST S<s>.<step> ..."; faults is counted by the caller). Recovering: a recovery re-runs stage
 * `stage`, elapsed_ms since it started ("GPU RECOVER <n> S<s> <ms>ms"; recoveries is counted by the caller). Slumber
 * (P1): "GPU SLP <s>s w<wakes> <ms>ms". */
void adreno830_status_running(void);
void adreno830_status_lost(uint8_t stage,uint16_t step,uint16_t reason,IOReturn ior);
void adreno830_status_recovering(uint8_t stage,uint32_t elapsed_ms);
void adreno830_status_slumber(uint32_t seconds,uint32_t wakes,uint32_t last_wake_ms);
/* Interrupt-safe stores (no publish; the next thread-context publish shows them). */
void adreno830_status_irq_off(uint32_t bits);                     /* A830IrqOff* */
void adreno830_status_sticky(unsigned index,uint32_t value);      /* keeps the last non-zero value */
static __attribute__((unused)) inline void adreno830_status_add32(uint32_t *counter,uint32_t n) {__atomic_fetch_add(counter,n,__ATOMIC_RELAXED);}
static __attribute__((unused)) inline void adreno830_status_add64(uint64_t *counter,uint64_t n) {__atomic_fetch_add(counter,n,__ATOMIC_RELAXED);}
/* The performance knobs S0 accepted (pagani-gpu-maxlevel, pagani-gpu-irq): kept until the next reset and written into the
 * run page's aux[0] (A830StatusKnobs) by every adreno830_status_dcvs. Store only. */
void adreno830_status_knobs(uint32_t maxlevel,uint32_t irq);
/* The DCVS thread's last valid GPU temperature (deci-degrees C): carried into the run page by the next adreno830_status_dcvs. */
void adreno830_status_temperature(int32_t deci);
/* The design profile's thermal loop (DCVS thread, once a second before the DCVS row): target, trend (A830StatusTrend*) and
 * A830StatusThermal* flags, carried into the run page's aux[3] (A830StatusThermal) by the next adreno830_status_dcvs. Store
 * only; a reset forgets it (the annibale profile never stores one: its DCVS row stays as it was). */
void adreno830_status_thermal(int32_t target_deci,uint32_t trend,uint32_t flags);
/* Bytes mapped in the GPU VM (every live BO: own, pooled, imported, scanout): carried into the MEM row by the next
 * adreno830_status_memory, so a leak of GPU memory shows as a "vm" that only grows. */
void adreno830_status_vm(uint64_t bytes);
/* The ring's queue period (DCVS thread, once a second, A830Fence::takeQueue): kept until the next reset and laid out by every
 * later publish at the end of the run page's row 3. Store only; null forgets it (row 3 goes back to its "wptr" layout). */
void adreno830_status_queue(const Adreno830StatusQueue *queue);
/* The GPU clients (DCVS thread, once a second, native_adreno_client_tick): carried into the MEM row by the next
 * adreno830_status_memory, kept until the next reset; their calls go into the meter line's window here, once. Store only; null
 * forgets them (the MEM row ends at its vm field). */
void adreno830_status_clients(const Adreno830StatusClients *clients);
/* The CP_SMMU_APERTURE outcome (A830Smmu::apertureState: 0 not run, 1 granted, 2 refused), stored by S3 for the meter line's
 * " ap<state>" (M14 P0). Store only; a reset forgets it (" ap-"). */
void adreno830_status_aperture(uint32_t state);
/* The ramoops meter line (M14 P0, ARCHITECTURE 8.8): the DCVS thread calls it once a second after storing the queue period and the
 * client figures. It folds the stored period into a window and, every Adreno830StatusMeterPeriods calls (a minute), while the overlay
 * shows a diagnostic page (pagani-gpu-status 2 or 3; the default 1 logs nothing new) and BootProgress's log runs
 * (boot_progress_trace_enabled), writes one line through boot_progress_trace when its text differs from the last one written:
 * "gpu meter rs <n>[ <avg>/<max>ms] fw <n>[ <avg>/<max>ms] n4 <n> ext <n> <busy>ms ctx <n> <max>/s poll <n>[ conn <live>/<peak> nos <n>
 * ovf <n> vmr <objects>/<spans> pf <alike>/<apart>/<undecided>/<polled>][ ca <alloc>/<map>/<free>/<import>/<submit>][ lk <conn>/<ring>/<memory>/<vm>]
 * [ im <maps>/<alias pass>/<their ms>][ vt <map ms>/<unmap ms>][ zf <MiB>/<ms>][ cs <tries>/<failed>/<BOs outside the pool>] ap<state|->", times in ms with one
 * decimal (averages to the nearest 0.1 ms, maxima up) up to ap's bracket, whole ms rounded up in the call figures (each of those
 * brackets left out while it is all 0, all of them with pagani-gpu-kopt bit 4 off), poll the window's periods whose completions were
 * seen without the fence interrupt (their rs and latencies are upper bounds, fw and n4 may be low: ARCHITECTURE 4.13.5), at most
 * Adreno830StatusMeterBytes - 1 characters (BootProgress continues a line past 200 characters in a '+' record). Nothing is drawn; thread
 * context only. */
enum : unsigned {Adreno830StatusMeterPeriods=60,Adreno830StatusMeterBytes=320};
/* The same call also writes the per-second line (2026-10-31, ARCHITECTURE 8.8), while adreno830_status_diag_lines() (pagani-diag, a
 * diagnostic page, the log running), for a second with a submission or at least Adreno830StatusSecondBurst calls into the driver: what the
 * minute's window cannot tell apart: "gpu sec rs <n>[ <longest>ms] ext <n>[ <longest>ms][ q <longest>ms d<depth>][ fw <longest>ms][ wf <longest>ms] cl <calls>[ ca
 * <alloc>/<map>/<free>/<import>/<submit>][ vt <map ms>/<unmap ms>][ im <import maps>][ pl <states> <ms>/<longest ms>][ vk <makings>
 * <ms>/<longest ms>][ cln <ms>/<longest ms>][ top <name> <calls> <class><n>...]": the service times of the second's longest render-server
 * and external job, its longest stamp to completion and the deepest ring, the longest external time ahead of a render-server job, the
 * longest fence wait, the calls of all connections, the second's longest call of each kind and VM table time, what the render server's
 * frontend did on the CPU since the last line (Adreno830StatusFrontend: pipeline states made, VkPipeline makings, surface cleans, each
 * bracket left out while it is all 0), and the process with the most calls with its classes (al mp fr im su wf cp ot, those not 0). Times
 * in ms with one decimal rounded up, the call and frontend figures in whole ms rounded up; ca, vt, im and wf need pagani-gpu-kopt bit 4,
 * vt bit 5 too. At most Adreno830StatusMeterBytes - 1 characters; a busy second's is about 120, so about 150 bytes a second through the
 * events ring, which the UFS log's rounds (sheng-log=1) keep from being lost: without that log the ring holds about three minutes of them. */
enum : unsigned {Adreno830StatusSecondBurst=1000};
void adreno830_status_meter(void);
/* The render server's report (the tunnel method, thread context): added up until a per-second line takes it; a second without a line
 * passes it on to the next. Sums saturate at 32 bits. Store only. */
void adreno830_status_frontend(const Adreno830StatusFrontend *frontend);
/* The run page inputs (DCVS thread, once a second): frequency, busy, levels and the residency of levels
 * first..first+count-1 in permille (count <= 16), and the memory row. They publish only when the text changed. */
void adreno830_status_dcvs(uint32_t mhz,uint32_t busy_permille,uint32_t gmu_level,uint32_t bus_level,uint32_t min_mhz,
                           uint32_t max_mhz,unsigned first,unsigned count,const uint16_t *residency_permille);
void adreno830_status_memory(uint32_t pool_mib,uint32_t used_mib,uint32_t imports,uint32_t coherent);
/* Pure: lays out the rows a status block shows in this mode and returns how many rows the overlay gets (0, 1 or 4).
 * Every row is NUL terminated and at most Adreno830StatusRowMax characters. Once S0 accepted the profile (profile_set),
 * row 0 ends with " p<profile>" (p1 annibale, p0 design) in every state, as long as the row has room for it: only the
 * longest FAIL and RUN rows (64-66 characters) leave it out. The RUN row then adds the performance knobs of the run page
 * (" m<n>", " i<1|0>"), each when it fits whole. */
unsigned adreno830_status_format(const Adreno830Status *status,char rows[Adreno830StatusRows][Adreno830StatusRowBytes],unsigned mode);
/* The same with the ring's queue period (null: exactly the layout above). Only the run page's rows 2 and 3 change. Row 3: "IRQ
 * <n> wait <n> to <n> late <n> | q <avg>/<max>ms d<depth> s<slow>" (wptr left out; it stays in the block); the four counters
 * take at most 6, 6, 5 and 4 characters (in full while they fit, then in k, M, ... rounded down) and avg <= 999, max <= 9999,
 * depth and slow <= 999, so the worst case is exactly 66 characters. avg is rounded to the nearest ms, max up (a period
 * whose max reads 16ms has no slow completion). " sw<contexts>" (<= 9999) follows when the period entered a new context and the
 * row has room for it whole. Row 2 (MEM): " fw<fw max>ms/<n4>" after " vm" while fw max is not 0 (fw max rounded up, <= 9999;
 * n4 <= 999: at most 13 characters, so the row stays within 66 and the client figures take what is left). */
unsigned adreno830_status_format(const Adreno830Status *status,char rows[Adreno830StatusRows][Adreno830StatusRowBytes],unsigned mode,
                                 const Adreno830StatusQueue *queue);
/* The same with the GPU clients as well (null: the layout above). Only the run page's MEM row changes: after " vm <MiB>" (and the
 * queue period's " fw...") it ends with " sc<MiB>" (own BOs outside the BO pool, while not 0 and while it fits whole) and the largest
 * client " <name>:<MiB>" or " <name>:<own>+<imports>" ("~" before the name for an orphan), the name cut to the room left and the field
 * left out whole below three characters of it, so the row stays within 66 characters with every field whole. */
unsigned adreno830_status_format(const Adreno830Status *status,char rows[Adreno830StatusRows][Adreno830StatusRowBytes],unsigned mode,
                                 const Adreno830StatusQueue *queue,const Adreno830StatusClients *clients);
/* Lays out adreno830_status.rows; when the text changed, seq += 1, (mode != 0) the rows go to boot_progress_gpu_rows
 * and the registry property is refreshed. Thread context only. */
void adreno830_status_publish(void);
/* Short overlay name of a stage (INPUTS, POWER, ...), and the long name used in the boot stage history. */
const char *adreno830_stage_name(uint8_t stage);
const char *adreno830_stage_title(uint8_t stage);
#endif

#include <string.h>

namespace {
bool arcUsable(const Sm8750RpmhArc &arc) {return arc.present && arc.count && arc.count<=Sm8750RpmhArcMaxLevels;}

IOReturn refuse(A830VoteTables *out,uint32_t step,uint32_t value,uint32_t resource,IOReturn result)
{
    out->error_step=step;out->error_value=value;out->error_resource=resource;
    return result;
}

/* annibale's GPU levels (kernel-sequences section 14 row 2 and 15.1 item 1; K/adreno8_cx.c:117-121 adreno8_boot_speeds):
 * the points all six K90 DT bins share, none with a qcom,acd-level, as {kHz, vlvl, DDR index}. GMU level g is entry g - 1. */
struct AnnibaleLevel {uint32_t khz,vlvl;uint8_t bus;};
constexpr AnnibaleLevel AnnibaleLevels[A830VotesAnnibaleLevels]={{160000,0x32,2},{222000,0x34,2},{342000,0x38,3}};

/* The annibale profile's table: each of its three points must be in the board's selected table with the same kHz, vlvl
 * and DDR index (they are on PKX110: ARCHITECTURE 4.1.4); kept with one DDR index and no ACD value (annibale votes
 * {1, level, bus} and never sends ACD, K/adreno8_hfi.c:553,658). */
IOReturn annibaleLevels(A830VoteTables *out)
{
    Adreno830Level picked[A830VotesAnnibaleLevels]={};
    for(unsigned i=0;i<A830VotesAnnibaleLevels;++i) {
        const AnnibaleLevel &want=AnnibaleLevels[i];
        unsigned k=0;
        while(k<out->levels && out->level[k].khz!=want.khz)++k;
        if(k==out->levels || out->level[k].vlvl!=want.vlvl || out->level[k].bus!=want.bus)
            return refuse(out,A830VotesStepLevels,i+1,want.khz,kIOReturnUnsupported);
        picked[i]=out->level[k];
        picked[i].bus_min=picked[i].bus_max=want.bus;
        picked[i].acd=0;
    }
    memset(out->level,0,sizeof out->level);
    for(unsigned i=0;i<A830VotesAnnibaleLevels;++i)out->level[i]=picked[i];
    out->levels=A830VotesAnnibaleLevels;
    out->initial=A830VotesAnnibaleInitial;   /* 160 MHz: the first vote {1, 1, 2} (K/adreno8_hfi.c:553) */
    out->fused=0;
    return kIOReturnSuccess;
}

/* The GX (index = GMU level) and CX vote tables, ARCHITECTURE 4.7.7. */
IOReturn voteTables(const Sm8750RpmhResources &res,const Adreno830Board &board,A830VoteTables *out)
{
    const Sm8750RpmhArc &secondary=A830Votes::gxSecondary(res);
    out->gx_secondary=&secondary==&res.gmxc?Sm8750RpmhResGmxc:Sm8750RpmhResMx;
    const bool linuxForm=out->options&A830VotesLinuxDependency;
    /* GMU level 0 is "off": no rail vote, no dependency, 0 Hz (KGSL setup_gx_arc_votes). */
    out->gx[0]={0,A830_DEP_VOTE_OFF,0};
    for(unsigned g=1;g<=out->levels;++g) {
        const Adreno830Level &level=out->level[g-1];
        uint32_t vote=0;
        if(A830Votes::arcVote(res.gfx,secondary,level.vlvl,&vote)!=kIOReturnSuccess)
            return refuse(out,A830VotesStepGx,g,level.vlvl,kIOReturnUnsupported);
        out->gx[g]={vote,A830Votes::dependencyVote(res.mx,level.vlvl,linuxForm),level.khz};
    }
    out->gx_count=uint8_t(out->levels+1);
    /* The GMU's own clock: off, then the two qcom,gmu-freq-table entries (KGSL setup_cx_arc_votes: cx.lvl over mx.lvl). */
    const uint32_t vlvl[A830VotesCxLevels]={0,board.gmu_vlvl[0],board.gmu_vlvl[1]};
    const uint32_t khz[A830VotesCxLevels]={0,board.gmu_khz[0],board.gmu_khz[1]};
    for(unsigned i=0;i<A830VotesCxLevels;++i) {
        if(i && (!vlvl[i] || !khz[i] || khz[i]<=khz[i-1]))return refuse(out,A830VotesStepCx,i,vlvl[i],kIOReturnBadArgument);
        uint32_t vote=0;
        if(A830Votes::arcVote(res.cx,res.mx,vlvl[i],&vote)!=kIOReturnSuccess)
            return refuse(out,A830VotesStepCx,i,vlvl[i],kIOReturnUnsupported);
        out->cx[i]={vote,khz[i]};
    }
    out->cx_count=A830VotesCxLevels;
    return kIOReturnSuccess;
}

/* H2F_MSG_TABLE / HFI_TABLE_GPU_PERF: {hdr, version 0, type}, then the GX entry {count, stride 3, {vote, dep, kHz}...} and
 * the CX entry {count, stride 2, {vote, kHz}...} (KGSL gen8_hfi_send_gpu_perf_table, HFI >= 2.6.1). */
void perfMessage(A830VoteTables *out)
{
    uint32_t *p=out->perf;
    unsigned n=0;
    p[n++]=0;
    p[n++]=0;
    p[n++]=A830_HFI_TABLE_GPU_PERF;
    p[n++]=out->gx_count;
    p[n++]=sizeof(A830GxVote)/4;
    for(unsigned g=0;g<out->gx_count;++g) {p[n++]=out->gx[g].vote;p[n++]=out->gx[g].dep;p[n++]=out->gx[g].khz;}
    p[n++]=out->cx_count;
    p[n++]=sizeof(A830CxVote)/4;
    for(unsigned i=0;i<out->cx_count;++i) {p[n++]=out->cx[i].vote;p[n++]=out->cx[i].khz;}
    p[0]=A830_HFI_HDR(A830_HFI_H2F_TABLE,A830_HFI_MSG_CMD,n,0);
    out->perf_dwords=uint8_t(n);
}

/* H2F_MSG_BW_VOTE_TBL (KGSL hfi_bwtable_cmd, adreno_rpmh_build_bw_table_cmd): the DDR rows {SH0, MC0, ACV} from the GMU
 * table encoder, the CNOC rows {CN0 0x40000000, CN0 0x60000001} (4.3.2: valid 0 only at CNOC level 0, only here). */
IOReturn bwMessage(const Sm8750RpmhResources &res,const Adreno830Board &board,A830VoteTables *out)
{
    if(!board.ddr_kbps || board.ddr_levels<2 || board.ddr_levels>A830VotesMaxDdr)
        return refuse(out,A830VotesStepDdr,board.ddr_levels,0,kIOReturnBadArgument);
    if(!res.cn0.present)return refuse(out,A830VotesStepCnoc,0,Sm8750RpmhResCn0,kIOReturnBadArgument);
    uint32_t *b=out->bw;
    memset(b,0,sizeof out->bw);
    for(unsigned i=0;i<board.ddr_levels;++i) {
        const uint32_t kbps=board.ddr_kbps[i];
        /* qcom,bus-table-ddr: level 0 is "no bandwidth", the rest strictly ascending. */
        if((i==0)!=(kbps==0) || (i>1 && kbps<=board.ddr_kbps[i-1]))
            return refuse(out,A830VotesStepDdr,i,kbps,kIOReturnBadArgument);
        uint32_t row[3]={},wait=0;
        if(A830Votes::bwRow(res,kbps,out->options,row,&wait)!=kIOReturnSuccess)
            return refuse(out,A830VotesStepDdr,i,kbps,kIOReturnBadArgument);
        for(unsigned j=0;j<3;++j)b[A830BwDdrData+i*A830_HFI_BW_MAX_DDR_CMDS+j]=row[j];
        out->ddr_kbps[i]=kbps;
        out->bw_wait_mask=wait;
    }
    out->ddr_levels=board.ddr_levels;
    b[A830BwLevelNum]=board.ddr_levels;
    b[A830BwCnocCmds]=1;
    b[A830BwDdrCmds]=3;
    b[A830BwCnocWait]=1;
    b[A830BwDdrWait]=out->bw_wait_mask;
    b[A830BwCnocAddrs]=res.cn0.addr;
    if(board.cnoc_levels[0])return refuse(out,A830VotesStepCnoc,0,board.cnoc_levels[0],kIOReturnBadArgument);
    for(unsigned c=0;c<A830_HFI_BW_MAX_CNOC_LEVELS;++c)
        b[A830BwCnocData+c*A830_HFI_BW_MAX_CNOC_CMDS]=board.cnoc_levels[c]?uint32_t(Sm8750RpmhCn0On):uint32_t(Sm8750RpmhCn0Off);
    b[A830BwDdrAddrs]=res.sh0.addr;
    b[A830BwDdrAddrs+1]=res.mc0.addr;
    b[A830BwDdrAddrs+2]=res.acv.addr;
    b[0]=A830_HFI_HDR(A830_HFI_H2F_BW_VOTE_TBL,A830_HFI_MSG_CMD,A830_HFI_BW_TABLE_DWORDS,0);
    return kIOReturnSuccess;
}

/* H2F_MSG_ACD_TBL (KGSL gen8_gmu_acd_probe): version 1, stride 1, bit g for every GMU level g with an acd value. */
IOReturn acdMessage(A830VoteTables *out)
{
    uint32_t *a=out->acd;
    memset(a,0,sizeof out->acd);
    unsigned n=0;
    uint32_t mask=0;
    for(unsigned g=1;g<=out->levels;++g) {
        const uint32_t value=out->level[g-1].acd;
        if(!value)continue;
        if(n>=A830VotesMaxAcd)return refuse(out,A830VotesStepAcd,g,value,kIOReturnBadArgument);
        mask|=1u<<g;
        a[A830AcdData+n++]=value;
    }
    a[0]=A830_HFI_HDR(A830_HFI_H2F_ACD_TBL,A830_HFI_MSG_CMD,A830_HFI_ACD_TABLE_DWORDS,0);
    a[A830AcdVersion]=A830AcdTableVersion;
    a[A830AcdEnableByLevel]=mask;
    a[A830AcdStride]=A830AcdTableStride;
    a[A830AcdNumLevels]=n;
    out->acd_mask=mask;
    out->acd_levels=uint8_t(n);
    return kIOReturnSuccess;
}

void copyLevels(const Sm8750GpuLevelTable &table,A830VoteTables *out)
{
    out->levels=table.count;
    out->initial=uint8_t(table.initial+1);
    out->bin=table.bin;
    out->fused=table.fused;
    for(unsigned i=0;i<table.count && i<Adreno830LevelMax;++i) {
        const Sm8750GpuLevel &from=table.levels[i];
        Adreno830Level &to=out->level[i];
        to.khz=from.khz;to.vlvl=from.vlvl;to.bus_min=from.bus_min;to.bus=from.bus;to.bus_max=from.bus_max;to.reserved=0;
        to.acd=from.acd;
    }
}

uint32_t optionsOf(const Adreno830Board &board)
{
    return ((board.knobs.hfi&1u)?uint32_t(A830VotesLinuxDependency):0u)|(board.knobs.maxlevel?uint32_t(A830VotesFullTable):0u);
}
}

A830VoteInputs A830Votes::inputsFor(const Adreno830Board &board,uint32_t speedBin,uint32_t socCode)
{
    return {speedBin,socCode,board.knobs.speedbin?1u:0u,optionsOf(board)};
}

/* ---- the pieces ---------------------------------------------------------------------------------------------------- */

const Sm8750RpmhArc &A830Votes::gxSecondary(const Sm8750RpmhResources &res)
{
    /* KGSL build_dcvs_table: a gmxc.lvl in cmd-db that is not a dummy carries the GX secondary vote, else mx.lvl. */
    return arcUsable(res.gmxc)?res.gmxc:res.mx;
}

IOReturn A830Votes::arcVote(const Sm8750RpmhArc &primary,const Sm8750RpmhArc &secondary,uint32_t vlvl,uint32_t *vote)
{
    if(!vote || !arcUsable(primary) || !arcUsable(secondary))return kIOReturnBadArgument;
    unsigned k=0;
    while(k<primary.count && primary.vlvl[k]<vlvl)++k;
    if(k==primary.count)return kIOReturnBadArgument;   /* no primary corner reaches the level */
    const uint32_t cur=primary.vlvl[k];
    unsigned j=0;
    while(j+1<secondary.count && secondary.vlvl[j]<cur)++j;   /* first secondary >= the corner, else the last */
    *vote=A830_ARC_VOTE(k,j,cur);
    return kIOReturnSuccess;
}

uint32_t A830Votes::dependencyVote(const Sm8750RpmhArc &mx,uint32_t vlvl,bool linuxForm)
{
    unsigned j=0;
    if(arcUsable(mx))
        while(j+1<mx.count && mx.vlvl[j]<vlvl)++j;   /* KGSL setup_dependency_domain_tbl: first mx >= vlvl, else the last */
    return linuxForm?A830_DEP_VOTE_LINUX(A830_DEP_CX_NONE,j):A830_DEP_VOTE(A830_DEP_CX_NONE,j);
}

IOReturn A830Votes::bwRow(const Sm8750RpmhResources &res,uint32_t kbps,uint32_t options,uint32_t data[3],uint32_t *wait)
{
    if(!data || !wait)return kIOReturnBadArgument;
    Sm8750RpmhRequest request;
    if(Sm8750RpmhGmuBwRequest(&res,kbps,&request)!=Sm8750RpmhOk || request.count!=3)return kIOReturnBadArgument;
    for(unsigned j=0;j<3;++j) {
        uint32_t word=request.cmd[j].data;
        /* KGSL without the GMU AB vote leaves x = 0 on the non-fixed BCMs (tcs_cmd_data with ab 0). */
        if((options&A830VotesBwNoAb) && j<2)word&=~(uint32_t(A830_BCM_VOTE_MAX)<<14);
        data[j]=word;
    }
    *wait=request.wait_mask;
    return kIOReturnSuccess;
}

uint32_t A830Votes::abQuantize(uint32_t abKbps,uint32_t topKbps)
{
    if(!abKbps)return 0;
    const uint64_t maxKbps=uint64_t(topKbps)*A830_DDR_CHANNELS;
    if(!maxKbps || abKbps>=maxKbps)return 0xFFFE;
    const uint64_t vote=uint64_t(abKbps)*65536/maxKbps;
    return vote?uint32_t(vote):1;
}

uint32_t A830Votes::bwWord(uint8_t bus,bool abSupported,uint32_t abKbps,uint32_t topKbps)
{
    /* No AB: KGSL's 0xFFFF0000 | bus, or annibale's bus alone (K/adreno8_hfi.c:553,658). */
    if(!abSupported)return (adreno830_annibale()?0u:uint32_t(A830_HFI_BW_NO_AB))|bus;
    return abQuantize(abKbps,topKbps)<<16|1u<<8|bus;
}

uint32_t A830Votes::ddrKbps(const A830VoteTables &tables,unsigned level)
{
    return level<tables.ddr_levels && level<A830VotesMaxDdr?tables.ddr_kbps[level]:0;
}

uint8_t A830Votes::levelAtOrAbove(const A830VoteTables &tables,uint32_t mhz)
{
    for(unsigned g=1;g<=tables.levels;++g)
        if(tables.level[g-1].khz>=uint64_t(mhz)*1000)return uint8_t(g);
    return 0;
}

uint8_t A830Votes::levelAtOrBelow(const A830VoteTables &tables,uint32_t mhz)
{
    uint8_t found=0;
    for(unsigned g=1;g<=tables.levels;++g)
        if(tables.level[g-1].khz<=uint64_t(mhz)*1000)found=uint8_t(g);
    return found;
}

uint64_t A830Votes::statusAux(const Sm8750RpmhResources &res,uint64_t aux[6])
{
    if(!aux)return 0;
    auto count=[](const Sm8750RpmhArc &arc)->uint64_t {return arc.present?arc.count:0xff;};
    aux[1]=count(res.gfx)|count(res.mx)<<8|count(res.cx)<<16|count(res.gmxc)<<24;
    aux[2]=res.sh0.unit|uint64_t(res.sh0.width)<<32;
    aux[3]=res.mc0.unit|uint64_t(res.mc0.width)<<32;
    aux[4]=res.acv.vcd|uint64_t(res.cn0.vcd)<<8;
    uint64_t valid=0;
    if(res.gfx.present && res.mx.present && res.cx.present)valid|=A830S0Arc;
    if(res.sh0.present && res.mc0.present && res.acv.present && res.cn0.present)valid|=A830S0Bcm;
    return valid;
}

/* ---- level selection (M1) -------------------------------------------------------------------------------------------- */

unsigned A830Votes::boardBins(const Adreno830Board &board,Sm8750GpuBin bins[Adreno830BinCount])
{
    unsigned n=0;
    for(unsigned i=0;i<Adreno830BinCount;++i) {
        if(!board.levels[i] || !board.level_count[i])break;
        Sm8750GpuBin &bin=bins[n++];
        bin={};
        const uint32_t skus=board.bin_sku_count[i];
        /* A DT group with qcom,sku-codes matches by SKU (any 0 or the SoC code); one without by qcom,speed-bin; a group with
         * both needs both (KGSL adreno_of_get_pwrlevels). */
        bin.flags=(skus?uint32_t(Sm8750GpuBinHasSku):0u)|((!skus || board.bin_speed[i])?uint32_t(Sm8750GpuBinHasSpeed):0u);
        bin.speed_bin=board.bin_speed[i];
        bin.sku_count=uint8_t(skus>0xff?0xff:skus);   /* more than 4 is refused by the selection */
        for(unsigned k=0;k<Adreno830BinSkus && k<skus;++k)bin.sku[k]=board.bin_sku[i][k];
        bin.initial=board.initial_level[i];
        bin.count=board.level_count[i];
        /* Adreno830Level and Sm8750GpuLevel are the same 16-byte layout (both headers assert it): the generated tables are
         * handed over as they are. */
        bin.levels=reinterpret_cast<const Sm8750GpuLevel *>(board.levels[i]);
    }
    return n;
}

IOReturn A830Votes::selectLevels(const Adreno830Board &board,const A830VoteInputs &inputs,A830VoteTables *out)
{
    if(!out)return kIOReturnBadArgument;
    Sm8750GpuBin bins[Adreno830BinCount];
    const unsigned count=boardBins(board,bins);
    if(!count)return refuse(out,A830VotesStepBins,0xff,0,kIOReturnBadArgument);
    Sm8750GpuLevelTable table;
    Sm8750SocInfoStatus status=Sm8750GpuLevelsCommon(bins,count,&table);
    if(status!=Sm8750SocInfoOk)return refuse(out,A830VotesStepLevels,status,count,kIOReturnBadArgument);
    /* The common prefix must be what the board was generated with (11 on PKX110): a disagreement means the generator and
     * the driver read the bins differently. */
    if(board.common_level_count && table.count!=board.common_level_count)
        return refuse(out,A830VotesStepCommon,table.count,board.common_level_count,kIOReturnBadArgument);
    /* Faster levels only with a fuse to match them against (4.1.3): without it the fallback SKU group would match. */
    const bool fused=inputs.fused && inputs.speed_bin!=A830VotesNoFuse;
    status=Sm8750GpuLevelsSelect(bins,count,inputs.speed_bin,inputs.soc_code,fused,&table);
    if(status!=Sm8750SocInfoOk)return refuse(out,A830VotesStepLevels,status,count,kIOReturnBadArgument);
    if(!table.count || table.count>Adreno830LevelMax || table.initial>=table.count)
        return refuse(out,A830VotesStepLevels,table.count,table.initial,kIOReturnBadArgument);
    copyLevels(table,out);
    return kIOReturnSuccess;
}

/* ---- build ------------------------------------------------------------------------------------------------------------ */

IOReturn A830Votes::build(const Sm8750RpmhResources &res,const Adreno830Board &board,const Sm8750GpuLevelTable &levels,
                          uint32_t options,A830VoteTables *out)
{
    if(!out)return kIOReturnBadArgument;
    memset(out,0,sizeof *out);
    const bool annibale=adreno830_annibale();
    /* annibale's bandwidth rows have x (AB) = 0 on SH0/MC0 (kernel-sequences 5.4, section 14 row 25). */
    out->options=options|(annibale?uint32_t(A830VotesBwNoAb):0u);
    out->bin=-1;
    if(!arcUsable(res.gfx) || !arcUsable(res.mx) || !arcUsable(res.cx))
        return refuse(out,A830VotesStepCmdDb,Sm8750RpmhArgument,
                      !arcUsable(res.gfx)?Sm8750RpmhResGfx:!arcUsable(res.mx)?Sm8750RpmhResMx:Sm8750RpmhResCx,
                      kIOReturnBadArgument);
    if(!res.sh0.present || !res.mc0.present || !res.acv.present || !res.cn0.present)
        return refuse(out,A830VotesStepCmdDb,Sm8750RpmhArgument,
                      !res.sh0.present?Sm8750RpmhResSh0:!res.mc0.present?Sm8750RpmhResMc0:
                      !res.acv.present?Sm8750RpmhResAcv:Sm8750RpmhResCn0,kIOReturnBadArgument);
    if(!levels.count || levels.count>Adreno830LevelMax || levels.initial>=levels.count)
        return refuse(out,A830VotesStepLevels,levels.count,levels.initial,kIOReturnBadArgument);
    for(unsigned i=0;i<levels.count;++i)
        if(!levels.levels[i].khz || !levels.levels[i].vlvl || (i && levels.levels[i].khz<=levels.levels[i-1].khz))
            return refuse(out,A830VotesStepLevels,i,levels.levels[i].khz,kIOReturnBadArgument);
    copyLevels(levels,out);
    if(annibale && !(options&A830VotesFullTable)) {
        const IOReturn narrowed=annibaleLevels(out);
        if(narrowed!=kIOReturnSuccess)return narrowed;
    } else if(annibale) {
        /* pagani-gpu-maxlevel: the design's whole table (levels, bus mapping, ACD values); the first vote stays annibale's
         * 160 MHz level, {1, 1, 2} on PKX110 (S5 picks it the same way). */
        const uint8_t first=A830Votes::levelAtOrAbove(*out,AnnibaleLevels[0].khz/1000u);
        out->initial=first?first:1;
    }
    IOReturn result=voteTables(res,board,out);
    if(result==kIOReturnSuccess)result=bwMessage(res,board,out);
    if(result==kIOReturnSuccess)result=acdMessage(out);
    if(result!=kIOReturnSuccess)return result;
    for(unsigned g=1;g<=out->levels;++g)
        if(out->level[g-1].bus>=out->ddr_levels || out->level[g-1].bus_max>=out->ddr_levels)
            return refuse(out,A830VotesStepDdr,g,out->level[g-1].bus_max,kIOReturnBadArgument);
    perfMessage(out);
    return kIOReturnSuccess;
}

IOReturn A830Votes::build(const Sm8750CmdDb &db,const Adreno830Board &board,const A830VoteInputs &inputs,A830VoteTables *out)
{
    if(!out)return kIOReturnBadArgument;
    /* The 128 KiB snapshot and the tables are the caller's (static); only the parsed resources live on the stack. */
    Sm8750RpmhResources res;
    const int parsed=Sm8750RpmhResourcesParse(&db,&res);
    if(parsed!=Sm8750RpmhOk) {
        memset(out,0,sizeof *out);
        out->bin=-1;
        return refuse(out,A830VotesStepCmdDb,uint32_t(parsed),res.failed,kIOReturnBadArgument);
    }
    A830VoteTables *selected=out;
    memset(selected,0,sizeof *selected);
    IOReturn result=selectLevels(board,inputs,selected);
    if(result!=kIOReturnSuccess)return result;
    Sm8750GpuLevelTable table={};
    table.count=selected->levels;table.initial=uint8_t(selected->initial-1);table.bin=selected->bin;table.fused=selected->fused;
    for(unsigned i=0;i<selected->levels;++i) {
        const Adreno830Level &from=selected->level[i];
        Sm8750GpuLevel &to=table.levels[i];
        to.khz=from.khz;to.vlvl=from.vlvl;to.bus_min=from.bus_min;to.bus=from.bus;to.bus_max=from.bus_max;to.reserved=0;
        to.acd=from.acd;
    }
    return build(res,board,table,inputs.options,out);
}

IOReturn A830Votes::build(const Sm8750CmdDb &db,const Adreno830Board &board,A830VoteTables *out)
{
    const A830VoteInputs inputs={A830VotesNoFuse,0,board.knobs.speedbin,optionsOf(board)};
    return build(db,board,inputs,out);
}

/* SPDX-License-Identifier: MIT */
/* Input: references/UniXNU-Adreno830/A830Hfi.h */
/* SPDX-License-Identifier: MIT */
#ifndef A830_HFI_H
#define A830_HFI_H
#include <IOKit/IOTypes.h>
#include <stdint.h>
/* Already included: A830Regs.h */
/* Already included: A830Votes.h */

/* Host side of the GMU HFI (ARCHITECTURE 4.7.5-4.7.6, the perf vote of 4.16, the slumber/IFPC/ACD messages of 4.17):
 *  - the queue table and the cmd/msg/dbg queues in the 16 KiB shared region at GMU VA 0x60008000 (CPU write-combined,
 *    GMU non-cached), Linux layout (queues at +0x1000/+0x2000/+0x3000) or, only as a fallback when no first ACK ever
 *    arrives, the KGSL layout (848 + i * 4096);
 *  - one command in flight at a time under the HFI mutex (ARCHITECTURE 2.3: every HFI user, the start sequence, DCVS,
 *    slumber and the 336 bottom half, goes through it);
 *  - ACK matching on the whole request header with bit 19 (RECORD) cleared on both sides (KGSL CMP_HFI_ACK_HDR);
 *    FEATURE_CTRL/GET_VALUE/SET_VALUE answers in the v5 form when the HFI minor version is above 4 (word 2 the value,
 *    word 3 the error), every other answer with word 2 the error;
 *  - waits by sleeping 100 us per round, 1 s per command (KGSL HFI_RSP_TIMEOUT); each round reads CM3_FW_INIT_RESULT
 *    (bits 0xE00: NMI, fail at once) and GMU2HOST_INTR_INFO (bit 15 CM3 fault: fatal; bit 23 only recorded);
 *  - firmware requests: F2H_MSG_ERR fatal, F2H_MSG_DEBUG recorded, F2H_MSG_MEM_ALLOC (20) and F2H_MSG_GMU_CNTR_REGISTER
 *    (110) fail at once with reason 22 (RB mode has nothing to answer them with), anything else counted and ignored;
 *  - the dbg queue is drained only by the thread holding the HFI mutex: after every command and from the 336 bottom
 *    half (drainDebug). Interrupt context never touches a queue index.
 * The class owns no hardware window: register access, sleeping, time and the mutex come from A830HfiIo.
 *
 * The annibale profile (A830Profile.h, read at run time) follows what the REDMI K90 port proved with the same GMU firmware
 * where kernel-sequences section 14 says so:
 *  - start(): no M7 (row 24: annibale sends no GET_VALUE); M5 {IFPC,0,0} must be acknowledged with data 0 and error 0
 *    (row 26); the version must also be major 2 (5.2 step 5); M9 and every later GX_BW_PERF_VOTE carry the bus level alone
 *    in bw, without KGSL's 0xFFFF0000 (row 24, 6.1: the first vote is {1, 1, 2});
 *  - the matching ACK: at least 3 dwords, FEATURE_CTRL 4 (data, error), and FEATURE_CTRL fails unless both are 0 whatever
 *    the HFI version (5.3, K/adreno8_hfi.c:193-220); a shorter one fails with reason 15, value its dwords, expect the need;
 *  - each poll clears GMU2HOST_INTR_INFO & (MSGQ | DBGQ) (K/adreno8_hfi.c:124: the GMU interrupts stay masked);
 *  - after a failed command the msg and dbg queues are drained for 3 s more before the failure is returned (drainLate,
 *    field-notes 9-1).
 * The design profile keeps ARCHITECTURE 4.7.5-4.7.6 as written. */

/* Register access in GPU dword offsets (A8XX_GMUCX_*, A8XX_GMUAO_*, A8XX_GMU_DTCM_*; inside the board's gmu window at byte
 * offset 4 * dword - 0x37000, ARCHITECTURE 0.3), and the thread services. */
struct A830HfiIo {
    void *context;
    uint32_t (*read)(void *context,uint32_t dword);
    void (*write)(void *context,uint32_t dword,uint32_t value);   /* must complete the store (str + dsb sy) before returning */
    void (*sleep)(void *context,uint32_t microseconds);           /* blocks the calling thread at least this long */
    uint64_t (*now)(void *context);                               /* monotonic microseconds */
    void (*lock)(void *context);                                  /* the HFI mutex (a sleeping lock, never taken in IRQ) */
    void (*unlock)(void *context);
    bool (*faulted)(void *context);   /* optional: the 336/337 handlers saw a fatal GMU fault (CM3 bit 15, WDOG_BITE) */
};

enum A830HfiLayout : uint32_t {A830HfiLayoutLinux,A830HfiLayoutKgsl};

/* HFI layout facts (A830Regs.h section 21): the KGSL table holds 17 queue headers (848 = ALIGN(24 + 17*48, 16)), KGSL's
 * debug queue priority is 40 (the Linux layout uses 10 for all three queues), the header size field is 8 bits (255 dwords
 * with the header), and the gmu window byte offset of a GPU dword offset is 4 * dword - 0x37000 (ARCHITECTURE 0.3). */
enum : uint32_t {A830HfiKgslQueueHeaders=A830_HFI_KGSL_QTBL_HEADERS,A830HfiKgslDbgPriority=A830_HFI_KGSL_DBG_PRIORITY,
                 A830HfiMaxPayload=A830_HFI_MAX_PAYLOAD,A830HfiGmuWindowBias=A830_GMU_WIN_DELTA};

/* start() options (ARCHITECTURE 4.7.6, 4.17). */
enum A830HfiStartFlag : uint32_t {
    A830HfiStartAcd=1u<<0,          /* M3: FEATURE_CTRL{ACD,1,0} + ACD table (pagani-gpu-acd=1, after the QMP val 1 message) */
    A830HfiStartIfpc=1u<<1,         /* M5 P2 form FEATURE_CTRL{IFPC,1,hysteresis} (fatal on error); else {IFPC,0,0} recorded */
    A830HfiStartDeferStart=1u<<2,   /* pagani-gpu-hfi bit1: M8 (START) is left to sendStart() after the OOB (KGSL order) */
    A830HfiStartQueryAb=1u<<3,      /* M7: GET_VALUE(GMU_AB_VOTE); its answer only enables AB votes, never fails */
};
inline constexpr uint32_t A830HfiStartDefault=A830HfiStartQueryAb;   /* P0: IFPC off form, no ACD, START before OOB */

struct A830HfiStartOptions {
    uint32_t flags;             /* A830HfiStartFlag */
    uint8_t level,bus;          /* M9 GX_BW_PERF_VOTE: GMU level (1..levels) and DDR level; 0xFF = no vote */
    uint32_t ifpc_hysteresis;   /* A830HfiStartIfpc: 0x1680 (300 us of XO) */
    uint32_t hfi_version;       /* DTCM HFI version read at B5; 0 = read it here */
};

enum : uint16_t {
    A830HfiStatusNone=0xffff,   /* a message not sent or not answered (= A830HfiNotSent of Adreno830Status.h) */
};
enum : uint32_t {
    A830HfiNoAb=0xffffffffu,    /* perfVote: no AB vote (bw[31:16] = 0xFFFF; annibale profile: 0) */
    A830HfiNoVote=0xffu,        /* level or bus "unchanged" (KGSL INVALID_DCVS_IDX) */
};
/* annibale's late poll after a failure (K/redwood_gpu_dispatch.c:166-178; field-notes 9-1 and its timeout table): the
 * GMU's own report of a failure often arrives after the driver stopped waiting, so the queues are read every 100 ms for 3 s
 * more (a round now and one after each of 30 steps) before the failure is reported. */
enum : uint32_t {A830HfiLateDrainUs=3000000,A830HfiLateDrainStepUs=100000};
/* Start messages M1..M9 (ARCHITECTURE 4.7.6); S5 step = 0x10 + M. */
enum A830HfiMessage : uint8_t {
    A830HfiM1Perf=1,A830HfiM2Bw=2,A830HfiM3Acd=3,A830HfiM5Ifpc=5,A830HfiM6CoreFwStart=6,A830HfiM7AbQuery=7,A830HfiM8Start=8,
    A830HfiM9Vote=9,A830HfiMessages=10,
};

/* One answer. */
struct A830HfiAck {
    uint32_t words[32];         /* the ACK as read: hdr, request hdr, results */
    uint8_t dwords;
    bool v5;                    /* FEATURE_CTRL/GET_VALUE/SET_VALUE with HFI minor > 4 */
    uint32_t error;             /* v5: word 3; else word 2 */
    uint32_t value;             /* v5: word 2; else 0 */
};

/* What failed (A830Hfi::failure()); the orchestrator copies it into adreno830_status (reg = the HFI header). */
struct A830HfiFailure {
    uint16_t step;              /* S5 step 0x11..0x19 for M1..M9, 0x10 for the transport itself, else the message id */
    uint16_t reason;            /* A830Reason: 5 timeout, 6 queue state, 13 NMI, 14 CM3 fault, 15 ACK status, 16 F2H_MSG_ERR,
                                   22 host resource request */
    IOReturn ior;
    uint32_t hdr;               /* the request header */
    uint32_t value;             /* ACK error, FW_INIT_RESULT, GMU2HOST_INTR_INFO, or the F2H message header */
    uint32_t expect;
    uint32_t f2h_id,f2h_code;   /* the firmware message that failed it */
    uint32_t f2h_data[16];
};

struct A830HfiStats {
    uint32_t sent,acks,stale_acks,timeouts,errors;
    uint32_t f2h_err,f2h_debug,f2h_log,f2h_unknown,f2h_resource,malformed;
    uint32_t dbg_messages,polls,queue_full;
    uint32_t info_bit23;        /* GMU2HOST bit 23 seen (Linux CM3 fault bit, record only) */
    uint32_t last_info;         /* last GMU2HOST_INTR_INFO read */
    uint32_t last_debug[4];     /* last F2H_MSG_DEBUG: hdr, type, timestamp, data */
    uint32_t last_unknown;      /* header of the last unexpected message */
    uint32_t last_err[18];      /* last F2H_MSG_ERR: hdr, code, data[16] */
    uint32_t votes,vote_failures;
    /* drainLate (annibale profile): drains done, rounds polled, messages found (ACKs that came too late, F2H_MSG_ERR), and
     * the last late F2H_MSG_ERR (hdr, code, data[16]). */
    uint32_t late_drains,late_rounds,late_messages,late_acks,late_errors;
    uint32_t late_err[18];
};

class A830Hfi {
public:
    /* The start options the board's knobs ask for (ARCHITECTURE 3.6): pagani-gpu-acd=1 adds M3 (the caller has sent the
     * QMP val 1 message), pagani-gpu-hfi bit1 moves M8 behind the OOB; M7 is always asked; IFPC stays off (P0). */
    static A830HfiStartOptions startOptions(const Adreno830Board &board,uint8_t level,uint8_t bus,uint32_t hfiVersion);

    /* Builds the queue table in `shared` (16 KiB at GMU VA `iova`) and clears every index. Only while the GMU is held in
     * reset (before B1), never while it runs. io must be set first (it supplies the lock). */
    IOReturn init(volatile uint32_t *shared,uint64_t iova);                               /* Linux layout */
    IOReturn init(volatile uint32_t *shared,uint64_t iova,A830HfiLayout layout);
    void setIo(const A830HfiIo &io);
    /* Before every GMU boot after the first (slumber wake, recovery, a cold-boot retry), GMU in reset: indexes to 0,
     * sequence numbers from 1 again, the started state cleared. */
    IOReturn resetQueues();
    /* The GMU is going down (forced off, slumber done): no message until the next resetQueues()/start(). */
    void stop();

    /* One command: payload excludes the header (dwords <= 254); waits for the matching ACK. ack may be null. On an ACK
     * whose status is non-zero the answer is still returned and the result is kIOReturnIOError (reason 15). An acknowledged
     * PREPARE_SLUMBER sent this way stops the HFI as prepareSlumber() does (A830PowerState sends it through here). */
    IOReturn send(uint8_t id,const uint32_t *payload,uint8_t dwords,A830HfiAck *ack);

    /* The start messages after B8 (ARCHITECTURE 4.7.6). P0 order: M1, M2, M5 {IFPC,0,0}, M6, M7, M8, M9; M3 between M2 and
     * M5 with A830HfiStartAcd; M8 left out with A830HfiStartDeferStart. Every ACK must be 0 except M5's off form and M7.
     * annibale profile: M1, M2, M5, M6, M8, M9 (A830HfiStartQueryAb is ignored, row 24), M5 strict, M9 bw = bus alone. */
    IOReturn start(const A830VoteTables &tables,uint8_t init_level,uint8_t init_bus);     /* A830HfiStartDefault */
    IOReturn start(const A830VoteTables &tables,const A830HfiStartOptions &options);
    IOReturn sendStart();                                                                  /* M8 alone */

    /* GX_BW_PERF_VOTE {ack_type 1, freq, bw} (4.16, KGSL gen8_gmu_dcvs_set): level 1..levels or 0xFF (unchanged),
     * bus 1..ddr_levels-1 or 0xFF; level 0 is refused (XO); nothing is sent when both are unchanged. While the HFI is
     * not started (slumber) the vote is only remembered (pending()) and kIOReturnSuccess returned. Without AB the bw word
     * is bus | 0xFFFF0000 (design) or the bus alone (annibale, K/adreno8_hfi.c:553,658: {1, level, bus}). */
    IOReturn perfVote(uint8_t level,uint8_t bus);
    IOReturn perfVote(uint8_t level,uint8_t bus,uint32_t ab_kbps);   /* ab_kbps: A830HfiNoAb = no AB vote */
    /* The same with the bw word built by the caller (A830Dcvs: A830Votes::bwWord): bits [7:0] the bus level (out of range =
     * unchanged), [15:8] the AB enable, [31:16] the quantized AB or 0xFFFF; AB bits are dropped unless the GMU takes AB. */
    IOReturn perfVoteBw(uint8_t level,uint32_t bw);
    /* PREPARE_SLUMBER {bw = bus | 0xFFFF0000, freq = level} (4.17 P1 step S5): level 1..levels, bus 1..ddr_levels-1; the HFI
     * counts as stopped once the GMU acknowledged it. */
    IOReturn prepareSlumber(uint8_t level,uint8_t bus);
    /* FEATURE_CTRL{feature, enable, data}, v5 answer. */
    IOReturn featureCtrl(uint32_t feature,uint32_t enable,uint32_t data,A830HfiAck *ack);
    /* M3: FEATURE_CTRL{ACD,1,0} then the ACD table (ARCHITECTURE 4.17 P3). */
    IOReturn sendAcd(const A830VoteTables &tables);
    /* GET_VALUE / SET_VALUE (v5). */
    IOReturn getValue(uint32_t type,uint32_t subtype,uint32_t *value);
    IOReturn setValue(uint32_t type,uint32_t subtype,uint32_t data);

    /* The 336 bottom half (A830Gmu::gmuWork): takes the HFI mutex and drains the dbg queue. An F2H_MSG_ERR or a host
     * resource request found there returns an error (the caller starts the recovery). */
    IOReturn drainDebug();
    /* annibale profile (field-notes 9-1 and P1 item 7, K/redwood_gpu_dispatch.c:166-178): after a failure or a hang verdict,
     * before it is reported, the msg and dbg queues are read every 100 ms for `microseconds` (default 3 s). Each round
     * clears GMU2HOST_INTR_INFO & (MSGQ | DBGQ) and stops at a CM3 fault or an NMI; every message is recorded in the late_*
     * statistics only (failure() keeps the original cause; a late ACK still proves the queue layout, firstAckSeen()); an
     * F2H_MSG_ERR (the report waited for) or a corrupt queue ends it. A failed command already drained this way, so the
     * call is a no-op until the next command or resetQueues(). Takes the HFI mutex. Design profile: nothing, 0.
     * Returns the number of messages drained. */
    uint32_t drainLate(uint32_t microseconds=A830HfiLateDrainUs);

    bool started() const {return started_;}
    bool abSupported() const {return ab_;}
    bool firstAckSeen() const {return first_ack_;}   /* false after a timeout of the very first command: try the KGSL layout */
    A830HfiLayout layout() const {return layout_;}
    uint32_t version() const {return version_;}
    uint16_t status(unsigned message) const {return message<A830HfiMessages?status_[message]:A830HfiStatusNone;}
    uint32_t header(unsigned message) const {return message<A830HfiMessages?headers_[message]:0;}
    const A830HfiFailure &failure() const {return failure_;}
    const A830HfiStats &stats() const {return stats_;}
    /* Last vote the GMU acknowledged (level 0: none yet) and the one remembered while stopped. */
    uint8_t currentLevel() const {return level_;}
    uint8_t currentBus() const {return bus_;}
    bool pending(uint8_t *level,uint8_t *bus) const;

private:
    struct Queue {uint32_t header,ring;};     /* dword index of the queue header and of the ring in the shared region */
    struct Message {uint32_t words[64];uint32_t dwords;};
    enum Outcome {Continue,Matched,Fatal};

    IOReturn transact(uint8_t id,const uint32_t *payload,uint32_t dwords,A830HfiAck *ack,uint16_t step,unsigned message,
                      bool tolerate);
    IOReturn exchange(uint8_t id,const uint32_t *payload,uint32_t dwords,A830HfiAck *ack,uint16_t step,unsigned message,
                      bool tolerate,bool *pushed);   /* transact without the annibale late drain */
    uint32_t drainLateLocked(uint32_t microseconds);
    IOReturn startLocked(const A830VoteTables &tables,const A830HfiStartOptions &options);
    IOReturn acdLocked(const A830VoteTables &tables);
    IOReturn perfVoteLocked(uint8_t level,uint32_t bw,uint16_t step,unsigned message);
    IOReturn voteLocked(uint8_t level,uint32_t bw);   /* perfVote/perfVoteBw: pending while stopped, checks, unchanged */
    IOReturn push(uint32_t header,const uint32_t *payload,uint32_t dwords);
    int pop(unsigned queue,Message *message);          /* 1 message, 0 empty, -1 corrupt */
    Outcome handle(const Message &message,uint32_t sent,A830HfiAck *ack,uint16_t step);
    IOReturn drainLocked(unsigned queue,uint16_t step);
    IOReturn fail(uint16_t step,uint16_t reason,IOReturn ior,uint32_t hdr,uint32_t value,uint32_t expect=0);
    uint32_t rd(uint32_t dword) const {return io_.read(io_.context,dword);}
    void wr(uint32_t dword,uint32_t value) const {io_.write(io_.context,dword,value);}
    bool v5(uint8_t id) const;
    void lock() const {if(io_.lock)io_.lock(io_.context);}
    void unlock() const {if(io_.unlock)io_.unlock(io_.context);}
    void layoutQueues();

    A830HfiIo io_{};
    volatile uint32_t *shared_=nullptr;
    uint64_t iova_=0;
    A830HfiLayout layout_=A830HfiLayoutLinux;
    Queue queue_[A830_HFI_QUEUE_COUNT]{};
    uint32_t seq_=0;
    uint32_t version_=0;
    bool ready_=false,started_=false,ab_=false,first_ack_=false,pending_=false;
    bool late_done_=false;    /* the last failure was drained already (drainLate) */
    uint8_t level_=0,bus_=0,pending_level_=0,pending_bus_=0;
    uint32_t gx_levels_=0;    /* GX entries of the tables start() sent (level bound of perfVote) */
    uint32_t bus_levels_=0;   /* DDR levels (bus bound) */
    uint32_t top_kbps_=0;     /* the top DDR level (AB quantization) */
    uint16_t status_[A830HfiMessages]{};
    uint32_t headers_[A830HfiMessages]{};
    A830HfiFailure failure_{};
    A830HfiStats stats_{};
};

/* read/write of io through the board's mapped gmu window (Device-nGnRE; every write followed by dsb sy). */
void A830HfiBindGmuWindow(A830HfiIo *io,volatile uint8_t *gmuWindow);

#ifndef ADRENO830_HOST_TEST
/* The kernel thread services for A830HfiIo (sleep: IODelay, which blocks above the spin threshold; now:
 * mach_absolute_time; lock/unlock: one IOLock allocated on first use, never freed). read/write/faulted stay the caller's.
 * Returns kIOReturnNoMemory when the IOLock cannot be allocated. */
IOReturn A830HfiKernelServices(A830HfiIo *io);
#endif
#endif

/* Already included: A830Profile.h */
/* Already included: Adreno830Status.h */
#ifndef ADRENO830_HOST_TEST
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#endif

namespace {
/* The shared region is Normal non-cacheable on both sides (CPU write-combined, GMU NC): queue data and indexes are
 * ordered with outer-shareable barriers, the doorbell (a Device write) after a dsb (4.7.5). */
inline void storeBarrier()
{
#if defined(__aarch64__)
    __asm__ volatile("dmb oshst" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_RELEASE);
#endif
}
inline void loadBarrier()
{
#if defined(__aarch64__)
    __asm__ volatile("dmb oshld" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
#endif
}
inline void fullBarrier()
{
#if defined(__aarch64__)
    __asm__ volatile("dmb osh" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
inline void doorbellBarrier()
{
#if defined(__aarch64__)
    __asm__ volatile("dsb st" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

constexpr uint32_t QueueDwords=A830_HFI_QUEUE_DWORDS;
constexpr uint32_t MaxPayload=A830HfiMaxPayload;   /* header + 254 = 255 dwords, the header's size field */
constexpr uint32_t KgslQueueHeaders=A830HfiKgslQueueHeaders;   /* 3 default + 14 dispatch queue headers */
constexpr uint32_t KgslDbgPriority=A830HfiKgslDbgPriority;
constexpr uint16_t StepTransport=0x10;             /* S5: the HFI itself (queue state, not a start message) */

uint32_t windowRead(void *context,uint32_t dword)
{
    return *reinterpret_cast<volatile const uint32_t *>(static_cast<uint8_t *>(context)+(4u*dword-A830HfiGmuWindowBias));
}
void windowWrite(void *context,uint32_t dword,uint32_t value)
{
    *reinterpret_cast<volatile uint32_t *>(static_cast<uint8_t *>(context)+(4u*dword-A830HfiGmuWindowBias))=value;
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

uint16_t clampStatus(uint32_t status) {return status>0xfffe?uint16_t(0xfffe):uint16_t(status);}

/* The bw bits of a vote without AB: KGSL's 0xFFFF0000 (design), nothing for annibale, whose votes are {1, level, bus}
 * (kernel-sequences 6.1 and section 14 row 24, K/adreno8_hfi.c:553,658). */
uint32_t noAbBits() {return adreno830_annibale()?0u:uint32_t(A830_HFI_BW_NO_AB);}

/* annibale's ACK contract (K/adreno8_hfi.c:193-220, kernel-sequences 5.3): 3 dwords at least (hdr, echo, status), 4 for
 * FEATURE_CTRL (hdr, echo, data, error). */
constexpr uint32_t AnnibaleAckDwords=3,AnnibaleFeatureAckDwords=4;
/* annibale's GMU2HOST bits cleared by every HFI poll: messages and debug queue (K/adreno8_hfi.c:124). */
constexpr uint32_t PollClear=A830_GMU2HOST_MSGQ|A830_GMU2HOST_DBGQ;
}

/* ---- set-up ---------------------------------------------------------------------------------------------------------- */

void A830HfiBindGmuWindow(A830HfiIo *io,volatile uint8_t *gmuWindow)
{
    if(!io || !gmuWindow)return;
    io->context=const_cast<uint8_t *>(gmuWindow);
    io->read=windowRead;
    io->write=windowWrite;
}

A830HfiStartOptions A830Hfi::startOptions(const Adreno830Board &board,uint8_t level,uint8_t bus,uint32_t hfiVersion)
{
    uint32_t flags=A830HfiStartDefault;
    if(board.knobs.acd)flags|=A830HfiStartAcd;
    if(board.knobs.hfi&2u)flags|=A830HfiStartDeferStart;
    return {flags,level,bus,A830_HFI_IFPC_HYSTERESIS,hfiVersion};
}

void A830Hfi::setIo(const A830HfiIo &io) {io_=io;}

void A830Hfi::layoutQueues()
{
    for(unsigned i=0;i<A830_HFI_QUEUE_COUNT;++i) {
        queue_[i].header=A830_HFI_QTBL_HDR_DWORDS+A830_HFI_QHDR_DWORDS*i;
        queue_[i].ring=(layout_==A830HfiLayoutKgsl?A830_HFI_KGSL_QUEUE_OFFSET(i):A830_HFI_QUEUE_OFFSET(i))/4;
    }
}

IOReturn A830Hfi::init(volatile uint32_t *shared,uint64_t iova) {return init(shared,iova,A830HfiLayoutLinux);}

IOReturn A830Hfi::init(volatile uint32_t *shared,uint64_t iova,A830HfiLayout layout)
{
    if(!shared || !io_.read || !io_.write || !io_.sleep || !io_.now || (iova&0xfff) ||
       iova+A830_GMU_HFI_BYTES>0x100000000ull || (layout!=A830HfiLayoutLinux && layout!=A830HfiLayoutKgsl))
        return kIOReturnBadArgument;
    lock();
    shared_=shared;iova_=iova;layout_=layout;
    layoutQueues();
    for(uint32_t i=0;i<A830_GMU_HFI_BYTES/4;++i)shared_[i]=0;
    /* Table header (Linux a6xx_hfi_init writes the size in bytes, KGSL init_queues in dwords; the firmware reads neither). */
    const bool kgsl=layout_==A830HfiLayoutKgsl;
    shared_[0]=0;
    shared_[1]=kgsl?A830_HFI_QTBL_HDR_DWORDS+KgslQueueHeaders*A830_HFI_QHDR_DWORDS:A830_HFI_QTBL_SIZE_BYTES;
    shared_[2]=A830_HFI_QTBL_HDR_DWORDS;
    shared_[3]=A830_HFI_QHDR_DWORDS;
    shared_[4]=A830_HFI_QUEUE_COUNT;
    shared_[5]=A830_HFI_QUEUE_COUNT;
    for(unsigned i=0;i<A830_HFI_QUEUE_COUNT;++i) {
        volatile uint32_t *h=shared_+queue_[i].header;
        const uint32_t priority=kgsl && i==A830_HFI_QUEUE_ID_DBG?KgslDbgPriority:A830_HFI_QUEUE_PRIORITY;
        h[A830_HFI_QHDR_STATUS]=A830_HFI_QUEUE_ENABLED;
        h[A830_HFI_QHDR_START_ADDR]=uint32_t(iova_)+queue_[i].ring*4;
        h[A830_HFI_QHDR_TYPE]=A830_HFI_QUEUE_TYPE(priority,i);
        h[A830_HFI_QHDR_QUEUE_SIZE]=QueueDwords;
        if(!kgsl) {   /* Linux a6xx_hfi_queue_init; KGSL leaves the watermarks and requests 0 */
            h[A830_HFI_QHDR_RX_WATERMARK]=1;
            h[A830_HFI_QHDR_TX_WATERMARK]=1;
            h[A830_HFI_QHDR_RX_REQUEST]=1;
        }
    }
    fullBarrier();
    ready_=true;
    first_ack_=false;
    unlock();
    return resetQueues();
}

IOReturn A830Hfi::resetQueues()
{
    if(!shared_)return kIOReturnNotReady;
    lock();
    for(unsigned i=0;i<A830_HFI_QUEUE_COUNT;++i) {
        volatile uint32_t *h=shared_+queue_[i].header;
        h[A830_HFI_QHDR_READ_INDEX]=0;
        h[A830_HFI_QHDR_WRITE_INDEX]=0;
    }
    fullBarrier();
    seq_=0;started_=false;ab_=false;level_=0;bus_=0;late_done_=false;
    for(unsigned m=0;m<A830HfiMessages;++m) {status_[m]=A830HfiStatusNone;headers_[m]=0;}
    failure_={};
    ready_=true;
    unlock();
    return kIOReturnSuccess;
}

void A830Hfi::stop()
{
    lock();
    started_=false;
    unlock();
}

bool A830Hfi::v5(uint8_t id) const
{
    return (id==A830_HFI_H2F_FEATURE_CTRL || id==A830_HFI_H2F_GET_VALUE || id==A830_HFI_H2F_SET_VALUE) &&
           A830_GMU_VER_MINOR(version_)>A830_GMU_HFI_V5_MINOR_ABOVE;
}

bool A830Hfi::pending(uint8_t *level,uint8_t *bus) const
{
    if(level)*level=pending_level_;
    if(bus)*bus=pending_bus_;
    return pending_;
}

IOReturn A830Hfi::fail(uint16_t step,uint16_t reason,IOReturn ior,uint32_t hdr,uint32_t value,uint32_t expect)
{
    failure_.step=step;failure_.reason=reason;failure_.ior=ior;
    failure_.hdr=hdr;failure_.value=value;failure_.expect=expect;
    ++stats_.errors;
    return ior;
}

/* ---- queues -------------------------------------------------------------------------------------------------------- */

/* One command into the cmd queue, padded to a multiple of 4 dwords with 0xFAFAFAFA, then the write index, then the doorbell
 * (KGSL gen8_hfi_queue_write / gen8_hfi_cmdq_write). Free space is (read - write - 1) mod size. */
IOReturn A830Hfi::push(uint32_t header,const uint32_t *payload,uint32_t dwords)
{
    volatile uint32_t *h=shared_+queue_[A830_HFI_QUEUE_ID_CMD].header;
    volatile uint32_t *ring=shared_+queue_[A830_HFI_QUEUE_ID_CMD].ring;
    uint32_t write=h[A830_HFI_QHDR_WRITE_INDEX];
    const uint32_t read=h[A830_HFI_QHDR_READ_INDEX];
    if(write>=QueueDwords || read>=QueueDwords || (write&3))
        return fail(StepTransport,A830ReasonUnexpectedState,kIOReturnIOError,header,write,read);
    const uint32_t total=dwords+1,aligned=(total+3)&~3u;
    if((read+QueueDwords-write-1)%QueueDwords<aligned) {
        ++stats_.queue_full;
        return fail(StepTransport,A830ReasonUnexpectedState,kIOReturnNoResources,header,write,read);
    }
    ring[write]=header;
    write=(write+1)%QueueDwords;
    for(uint32_t i=0;i<dwords;++i) {ring[write]=payload[i];write=(write+1)%QueueDwords;}
    for(uint32_t i=total;i<aligned;++i) {ring[write]=A830_HFI_FILL_WORD;write=(write+1)%QueueDwords;}
    storeBarrier();
    h[A830_HFI_QHDR_WRITE_INDEX]=write;
    doorbellBarrier();
    wr(A8XX_GMUCX_HOST2GMU_INTR_SET,A830_HOST2GMU_HFI_DOORBELL);
    ++stats_.sent;
    return kIOReturnSuccess;
}

/* One message out of a GMU-written queue: size from header [15:8], copied across the wrap, then
 * read = ALIGN(read + size, 4) mod size (KGSL gen8_hfi_queue_read). Messages longer than the buffer are skipped whole. */
int A830Hfi::pop(unsigned queue,Message *message)
{
    volatile uint32_t *h=shared_+queue_[queue].header;
    volatile const uint32_t *ring=shared_+queue_[queue].ring;
    uint32_t read=h[A830_HFI_QHDR_READ_INDEX];
    const uint32_t write=h[A830_HFI_QHDR_WRITE_INDEX];
    if(read==write)return 0;
    if(read>=QueueDwords || write>=QueueDwords)return -1;
    loadBarrier();
    const uint32_t first=ring[read],size=A830_HFI_HDR_DWORDS(first);
    const uint32_t available=(write+QueueDwords-read)%QueueDwords;
    if(!size || size>available)return -1;
    message->dwords=size<64?size:64;
    if(size>64)++stats_.malformed;
    for(uint32_t i=0;i<size;++i) {
        if(i<64)message->words[i]=ring[read];
        read=(read+1)%QueueDwords;
    }
    read=((read+3)&~3u)%QueueDwords;
    fullBarrier();
    h[A830_HFI_QHDR_READ_INDEX]=read;
    return 1;
}

/* ACKs and firmware requests (4.7.5). sent = the header waited for (0: none, a drain). */
A830Hfi::Outcome A830Hfi::handle(const Message &message,uint32_t sent,A830HfiAck *ack,uint16_t step)
{
    const uint32_t hdr=message.words[0];
    if(A830_HFI_HDR_TYPE(hdr)==A830_HFI_MSG_ACK) {
        ++stats_.acks;
        /* KGSL CMP_HFI_ACK_HDR: the whole request header, RECORD (bit 19) cleared on both sides. */
        if(sent && message.dwords>=2 && (message.words[1]&~A830_HFI_HDR_RECORD)==(sent&~A830_HFI_HDR_RECORD)) {
            if(ack) {
                *ack={};
                ack->dwords=uint8_t(message.dwords<32?message.dwords:32);
                for(unsigned i=0;i<ack->dwords;++i)ack->words[i]=message.words[i];
            }
            first_ack_=true;
            return Matched;
        }
        /* An answer to something else (a command that timed out earlier): recorded, the wait goes on. */
        ++stats_.stale_acks;
        stats_.last_unknown=message.dwords>=2?message.words[1]:hdr;
        return Continue;
    }
    switch(A830_HFI_HDR_ID(hdr)) {
    case A830_HFI_F2H_ERR:
        ++stats_.f2h_err;
        for(unsigned i=0;i<18;++i)stats_.last_err[i]=i<message.dwords?message.words[i]:0;
        failure_.f2h_id=A830_HFI_F2H_ERR;
        failure_.f2h_code=message.dwords>1?message.words[1]:0;
        for(unsigned i=0;i<16;++i)failure_.f2h_data[i]=i+2<message.dwords?message.words[i+2]:0;
        fail(step,A830ReasonF2hError,kIOReturnIOError,sent,hdr);
        return Fatal;
    case A830_HFI_F2H_DEBUG:
        ++stats_.f2h_debug;
        for(unsigned i=0;i<4;++i)stats_.last_debug[i]=i<message.dwords?message.words[i]:0;
        return Continue;
    case A830_HFI_F2H_LOG_BLOCK:
        ++stats_.f2h_log;
        return Continue;
    case A830_HFI_F2H_MEM_ALLOC:
    case A830_HFI_F2H_GMU_CNTR_REGISTER:
        /* Requests that need a host answer RB mode does not have: fail now instead of after the 1 s timeout. */
        ++stats_.f2h_resource;
        failure_.f2h_id=A830_HFI_HDR_ID(hdr);
        failure_.f2h_code=message.dwords>1?message.words[1]:0;
        for(unsigned i=0;i<16;++i)failure_.f2h_data[i]=i+2<message.dwords?message.words[i+2]:0;
        fail(step,A830ReasonGmuHostResource,kIOReturnUnsupported,sent,hdr);
        return Fatal;
    default:
        ++stats_.f2h_unknown;
        stats_.last_unknown=hdr;
        return Continue;
    }
}

/* Drains a GMU-written queue outside a command. A corrupt queue is skipped (read = write) and counted: it carries no
 * answer anyone waits for. */
IOReturn A830Hfi::drainLocked(unsigned queue,uint16_t step)
{
    IOReturn result=kIOReturnSuccess;
    Message message;
    int popped;
    while((popped=pop(queue,&message))>0) {
        if(queue==A830_HFI_QUEUE_ID_DBG)++stats_.dbg_messages;
        if(handle(message,0,nullptr,step)==Fatal && result==kIOReturnSuccess)result=failure_.ior;
    }
    if(popped<0) {
        ++stats_.malformed;
        volatile uint32_t *h=shared_+queue_[queue].header;
        const uint32_t write=h[A830_HFI_QHDR_WRITE_INDEX];
        if(write<QueueDwords)h[A830_HFI_QHDR_READ_INDEX]=write;
    }
    return result;
}

/* ---- one command ---------------------------------------------------------------------------------------------------- */

IOReturn A830Hfi::transact(uint8_t id,const uint32_t *payload,uint32_t dwords,A830HfiAck *ack,uint16_t step,
                           unsigned message,bool tolerate)
{
    bool pushed=false;
    const IOReturn result=exchange(id,payload,dwords,ack,step,message,tolerate,&pushed);
    /* annibale: a command that reached the queue and failed is followed by the late drain before the caller reports it
     * (field-notes 9-1). failure() is the command's own. */
    if(result!=kIOReturnSuccess && pushed && adreno830_annibale())(void)drainLateLocked(A830HfiLateDrainUs);
    return result;
}

IOReturn A830Hfi::exchange(uint8_t id,const uint32_t *payload,uint32_t dwords,A830HfiAck *ack,uint16_t step,
                           unsigned message,bool tolerate,bool *pushed)
{
    late_done_=false;
    if(!ready_ || !shared_)return fail(step,A830ReasonUnexpectedState,kIOReturnNotReady,0,0);
    if(dwords>MaxPayload || (dwords && !payload))return fail(step,A830ReasonArgument,kIOReturnBadArgument,id,dwords);
    const bool annibale=adreno830_annibale();
    seq_=(seq_+1)&0xfffu;
    const uint32_t header=A830_HFI_HDR(id,A830_HFI_MSG_CMD,dwords+1,seq_);
    if(message && message<A830HfiMessages)headers_[message]=header;
    *pushed=true;
    IOReturn result=push(header,payload,dwords);
    if(result!=kIOReturnSuccess)return result;
    A830HfiAck local;
    A830HfiAck *answer=ack?ack:&local;
    const uint64_t deadline=io_.now(io_.context)+A830_T_HFI_ACK_US;
    bool matched=false,bit23=false;
    for(;;) {
        const uint32_t info=rd(A8XX_GMUCX_GMU2HOST_INTR_INFO);
        stats_.last_info=info;
        if((info&A830_GMU2HOST_CM3_FAULT_LINUX) && !bit23) {bit23=true;++stats_.info_bit23;}   /* record only */
        if(info&A830_GMU2HOST_CM3_FAULT)return fail(step,A830ReasonGmuFault,kIOReturnIOError,header,info,0);
        if(io_.faulted && io_.faulted(io_.context))return fail(step,A830ReasonGmuFault,kIOReturnIOError,header,info,0);
        /* annibale polls with the GMU interrupts masked and clears the message and debug bits each round. */
        const uint32_t clear=info&(annibale?PollClear:uint32_t(A830_GMU2HOST_MSGQ));
        if(clear)wr(A8XX_GMUCX_GMU2HOST_INTR_CLR,clear);
        Message incoming;
        int popped;
        while((popped=pop(A830_HFI_QUEUE_ID_MSG,&incoming))>0) {
            const Outcome outcome=handle(incoming,header,answer,step);
            if(outcome==Fatal)return failure_.ior;
            if(outcome==Matched)matched=true;
        }
        if(popped<0) {
            volatile uint32_t *h=shared_+queue_[A830_HFI_QUEUE_ID_MSG].header;
            return fail(step,A830ReasonUnexpectedState,kIOReturnIOError,header,h[A830_HFI_QHDR_READ_INDEX],
                        h[A830_HFI_QHDR_WRITE_INDEX]);
        }
        if(matched)break;
        const uint32_t init=rd(A8XX_GMUCX_CM3_FW_INIT_RESULT);
        if(init&A830_GMU_FW_INIT_NMI_MASK)return fail(step,A830ReasonGmuNmi,kIOReturnIOError,header,init,0);
        if(io_.now(io_.context)>=deadline) {
            ++stats_.timeouts;
            return fail(step,A830ReasonTimeout,kIOReturnTimeout,header,info,0);
        }
        io_.sleep(io_.context,A830_POLL_STEP_US);
        ++stats_.polls;
    }
    /* v5 (FEATURE_CTRL/GET_VALUE/SET_VALUE, HFI minor > 4): word 2 the value, word 3 the error; else word 2 the error. */
    answer->v5=v5(id);
    if(answer->v5) {
        answer->value=answer->dwords>2?answer->words[2]:0;
        answer->error=answer->dwords>3?answer->words[3]:0;
    } else {
        answer->value=0;
        answer->error=answer->dwords>2?answer->words[2]:0;
    }
    /* KGSL treats a non-zero FEATURE_CTRL/SET_VALUE value as a failure too; GET_VALUE's value is the answer. */
    uint32_t status=answer->error?answer->error:(answer->v5 && id!=A830_HFI_H2F_GET_VALUE?answer->value:0);
    if(annibale) {
        /* annibale (K/adreno8_hfi.c:193-220, section 14 row 26): a short ACK fails; FEATURE_CTRL is read as data, error
         * whatever the HFI version and passes only with both 0 (K90: all five FEATURE_CTRL answered 0/0). */
        const uint32_t need=id==A830_HFI_H2F_FEATURE_CTRL?AnnibaleFeatureAckDwords:AnnibaleAckDwords;
        if(answer->dwords<need)return fail(step,A830ReasonHfiStatus,kIOReturnIOError,header,answer->dwords,need);
        if(id==A830_HFI_H2F_FEATURE_CTRL) {
            answer->v5=true;answer->value=answer->words[2];answer->error=answer->words[3];
            status=answer->error?answer->error:answer->value;
        }
    }
    if(message && message<A830HfiMessages)status_[message]=clampStatus(status);
    /* The dbg queue, once per command, in the thread that holds the HFI mutex. */
    const IOReturn drained=drainLocked(A830_HFI_QUEUE_ID_DBG,step);
    if(status && !tolerate)return fail(step,A830ReasonHfiStatus,kIOReturnIOError,header,status,0);
    return drained;
}

IOReturn A830Hfi::send(uint8_t id,const uint32_t *payload,uint8_t dwords,A830HfiAck *ack)
{
    lock();
    const IOReturn result=transact(id,payload,dwords,ack,id,0,false);
    if(result==kIOReturnSuccess && id==A830_HFI_H2F_PREPARE_SLUMBER)started_=false;
    unlock();
    return result;
}

/* ---- start (ARCHITECTURE 4.7.6) ----------------------------------------------------------------------------------- */

IOReturn A830Hfi::acdLocked(const A830VoteTables &tables)
{
    constexpr uint16_t step=StepTransport+A830HfiM3Acd;
    if(!tables.acd_levels || A830_HFI_HDR_ID(tables.acd[0])!=A830_HFI_H2F_ACD_TBL ||
       A830_HFI_HDR_DWORDS(tables.acd[0])!=A830_HFI_ACD_TABLE_DWORDS)
        return fail(step,A830ReasonArgument,kIOReturnBadArgument,tables.acd[0],tables.acd_levels);
    const uint32_t feature[3]={A830_HFI_FEATURE_ACD,1,0};
    IOReturn result=transact(A830_HFI_H2F_FEATURE_CTRL,feature,3,nullptr,step,0,false);
    if(result!=kIOReturnSuccess)return result;
    return transact(A830_HFI_H2F_ACD_TBL,tables.acd+1,A830_HFI_ACD_TABLE_DWORDS-1,nullptr,step,A830HfiM3Acd,false);
}

IOReturn A830Hfi::perfVoteLocked(uint8_t level,uint32_t bw,uint16_t step,unsigned message)
{
    const uint32_t payload[3]={A830_HFI_GX_BW_PERF_ACK_BLOCK,level,bw};
    const IOReturn result=transact(A830_HFI_H2F_GX_BW_PERF_VOTE,payload,3,nullptr,step,message,false);
    if(result!=kIOReturnSuccess) {++stats_.vote_failures;return result;}
    ++stats_.votes;
    if(level!=A830HfiNoVote)level_=level;
    if((bw&0xffu)!=A830HfiNoVote)bus_=uint8_t(bw&0xffu);
    pending_=false;
    return kIOReturnSuccess;
}

IOReturn A830Hfi::startLocked(const A830VoteTables &tables,const A830HfiStartOptions &options)
{
    if(!ready_ || !shared_)return fail(StepTransport,A830ReasonUnexpectedState,kIOReturnNotReady,0,0);
    for(unsigned m=0;m<A830HfiMessages;++m) {status_[m]=A830HfiStatusNone;headers_[m]=0;}
    failure_={};
    started_=false;ab_=false;
    /* The tables as A830Votes built them: right ids and sizes, an off level plus at least one GPU level. */
    if(tables.perf_dwords<5 || A830_HFI_HDR_ID(tables.perf[0])!=A830_HFI_H2F_TABLE ||
       A830_HFI_HDR_DWORDS(tables.perf[0])!=tables.perf_dwords || tables.gx_count<2 || tables.gx_count>A830VotesMaxGx ||
       A830_HFI_HDR_ID(tables.bw[0])!=A830_HFI_H2F_BW_VOTE_TBL ||
       A830_HFI_HDR_DWORDS(tables.bw[0])!=A830_HFI_BW_TABLE_DWORDS || tables.ddr_levels<2 ||
       tables.ddr_levels>A830VotesMaxDdr)
        return fail(StepTransport,A830ReasonArgument,kIOReturnBadArgument,tables.perf[0],tables.gx_count,tables.ddr_levels);
    if(options.level!=A830HfiNoVote && (!options.level || options.level>=tables.gx_count))
        return fail(StepTransport+A830HfiM9Vote,A830ReasonArgument,kIOReturnBadArgument,0,options.level,tables.gx_count);
    if(options.bus!=A830HfiNoVote && options.bus>=tables.ddr_levels)
        return fail(StepTransport+A830HfiM9Vote,A830ReasonArgument,kIOReturnBadArgument,0,options.bus,tables.ddr_levels);
    version_=options.hfi_version?options.hfi_version:rd(A8XX_GMU_DTCM_HFI_VERSION);
    const bool annibale=adreno830_annibale();
    /* HFI 2.6.1 and later take H2F_MSG_TABLE; older firmware would need PERF_TBL, which this driver never sends. annibale
     * also wants major version 2 (K/adreno8_hfi.c:355: "requires v2.6.1 or later v2"). */
    if(version_<A830_GMU_HFI_TABLE_FORMAT_MIN || (annibale && A830_GMU_VER_MAJOR(version_)!=A830_GMU_VER_MAJOR(A830_GMU_HFI_VERSION)))
        return fail(StepTransport,A830ReasonUnexpectedState,kIOReturnUnsupported,0,version_,A830_GMU_HFI_TABLE_FORMAT_MIN);
    gx_levels_=tables.gx_count;
    bus_levels_=tables.ddr_levels;
    top_kbps_=tables.ddr_kbps[tables.ddr_levels-1];

    IOReturn result;
    /* M1 perf table, M2 bandwidth table. */
    if((result=transact(A830_HFI_H2F_TABLE,tables.perf+1,tables.perf_dwords-1u,nullptr,StepTransport+A830HfiM1Perf,
                        A830HfiM1Perf,false))!=kIOReturnSuccess)
        return result;
    if((result=transact(A830_HFI_H2F_BW_VOTE_TBL,tables.bw+1,A830_HFI_BW_TABLE_DWORDS-1,nullptr,StepTransport+A830HfiM2Bw,
                        A830HfiM2Bw,false))!=kIOReturnSuccess)
        return result;
    /* M3 (P3): ACD, only after the AOP was told ACD is on (QMP val 1). */
    if((options.flags&A830HfiStartAcd) && (result=acdLocked(tables))!=kIOReturnSuccess)return result;
    /* M5: IFPC. P0 sends the off form explicitly (annibale ordinary mode); KGSL never sends it with IFPC off, so the
     * firmware default is off and a non-zero answer is only recorded. P2: on with the hysteresis, fatal on error.
     * annibale: the off form must be answered 0/0 as well (K/adreno8_hfi.c:717, section 14 row 26). */
    const bool ifpc=options.flags&A830HfiStartIfpc;
    const uint32_t feature[3]={A830_HFI_FEATURE_IFPC,ifpc?1u:0u,
                               ifpc?(options.ifpc_hysteresis?options.ifpc_hysteresis:A830_HFI_IFPC_HYSTERESIS):0u};
    if((result=transact(A830_HFI_H2F_FEATURE_CTRL,feature,3,nullptr,StepTransport+A830HfiM5Ifpc,A830HfiM5Ifpc,
                        !ifpc && !annibale))!=kIOReturnSuccess)
        return result;
    /* M6 CORE_FW_START {handle 0}. */
    const uint32_t handle=0;
    if((result=transact(A830_HFI_H2F_CORE_FW_START,&handle,1,nullptr,StepTransport+A830HfiM6CoreFwStart,
                        A830HfiM6CoreFwStart,false))!=kIOReturnSuccess)
        return result;
    started_=true;
    /* M7 (optional): does the GMU take AB votes? Its answer only enables them (KGSL first boot). annibale never asks
     * (kernel-sequences 5.5: no GET_VALUE; section 14 row 24: the first round drops M7), so its votes carry no AB. */
    if((options.flags&A830HfiStartQueryAb) && !annibale) {
        const uint32_t query[2]={A830_HFI_VALUE_GMU_AB_VOTE,0};
        A830HfiAck answer;
        result=transact(A830_HFI_H2F_GET_VALUE,query,2,&answer,StepTransport+A830HfiM7AbQuery,A830HfiM7AbQuery,true);
        if(result!=kIOReturnSuccess) {started_=false;return result;}
        ab_=answer.v5 && !answer.error && answer.value==1;
    }
    /* M8 START before the OOB (1.3 item 10), unless pagani-gpu-hfi bit1 moves it behind the OOB (sendStart). */
    if(!(options.flags&A830HfiStartDeferStart) &&
       (result=transact(A830_HFI_H2F_START,nullptr,0,nullptr,StepTransport+A830HfiM8Start,A830HfiM8Start,false))!=
       kIOReturnSuccess) {
        started_=false;
        return result;
    }
    /* M9 the initial GX/bus vote (no AB: KGSL's first default vote precedes the AB query). annibale: {1, 1, 2}, the bus
     * level alone in bw (kernel-sequences 6.1, K/adreno8_hfi.c:553; the level and bus come from its 160 MHz table row). */
    if(options.level!=A830HfiNoVote || options.bus!=A830HfiNoVote) {
        const uint8_t bus=options.bus!=A830HfiNoVote && options.bus>0?options.bus:uint8_t(A830HfiNoVote);
        result=perfVoteLocked(options.level,noAbBits()|bus,StepTransport+A830HfiM9Vote,A830HfiM9Vote);
        if(result!=kIOReturnSuccess) {started_=false;return result;}
    }
    return kIOReturnSuccess;
}

IOReturn A830Hfi::start(const A830VoteTables &tables,uint8_t init_level,uint8_t init_bus)
{
    const A830HfiStartOptions options={A830HfiStartDefault,init_level,init_bus,A830_HFI_IFPC_HYSTERESIS,0};
    return start(tables,options);
}

IOReturn A830Hfi::start(const A830VoteTables &tables,const A830HfiStartOptions &options)
{
    lock();
    const IOReturn result=startLocked(tables,options);
    unlock();
    return result;
}

IOReturn A830Hfi::sendStart()
{
    lock();
    const IOReturn result=transact(A830_HFI_H2F_START,nullptr,0,nullptr,StepTransport+A830HfiM8Start,A830HfiM8Start,false);
    unlock();
    return result;
}

/* ---- run time ------------------------------------------------------------------------------------------------------ */

IOReturn A830Hfi::voteLocked(uint8_t level,uint32_t bw)
{
    const uint8_t bus=uint8_t(bw&0xffu);
    if(!ready_ || !started_) {
        /* GMU in slumber (or not started yet): remember the target, the next start() sends it in M9 (4.16). */
        pending_=true;pending_level_=level;pending_bus_=bus;
        return kIOReturnSuccess;
    }
    /* GMU level 0 (XO) is never voted (KGSL gen8_gmu_dcvs_set). */
    if(!level || (level!=A830HfiNoVote && level>=gx_levels_))
        return fail(A830_HFI_H2F_GX_BW_PERF_VOTE,A830ReasonArgument,kIOReturnBadArgument,0,level,gx_levels_);
    /* A bus level outside (0, levels) means "unchanged", as KGSL does; AB bits only for a GMU that takes AB votes (never in
     * the annibale profile, whose bw is the bus level alone). */
    bw=(bw&~0xffu)|(bus>0 && bus<bus_levels_?bus:uint32_t(A830HfiNoVote));
    if(!ab_)bw=noAbBits()|(bw&0xffu);
    if(level==A830HfiNoVote && bw==(noAbBits()|A830HfiNoVote))return kIOReturnSuccess;   /* nothing to change */
    return perfVoteLocked(level,bw,A830_HFI_H2F_GX_BW_PERF_VOTE,0);
}

IOReturn A830Hfi::perfVote(uint8_t level,uint8_t bus) {return perfVote(level,bus,A830HfiNoAb);}

IOReturn A830Hfi::perfVote(uint8_t level,uint8_t bus,uint32_t ab_kbps)
{
    lock();
    const bool ab=ab_ && ab_kbps!=A830HfiNoAb;
    const IOReturn result=voteLocked(level,A830Votes::bwWord(bus,ab,ab?ab_kbps:0,top_kbps_));
    unlock();
    return result;
}

IOReturn A830Hfi::perfVoteBw(uint8_t level,uint32_t bw)
{
    lock();
    const IOReturn result=voteLocked(level,bw);
    unlock();
    return result;
}

IOReturn A830Hfi::prepareSlumber(uint8_t level,uint8_t bus)
{
    lock();
    IOReturn result;
    if(!ready_ || !started_) {
        result=fail(A830_HFI_H2F_PREPARE_SLUMBER,A830ReasonUnexpectedState,kIOReturnNotReady,0,0);
    } else if(!level || level>=gx_levels_ || !bus || bus>=bus_levels_) {
        result=fail(A830_HFI_H2F_PREPARE_SLUMBER,A830ReasonArgument,kIOReturnBadArgument,0,level|uint32_t(bus)<<8);
    } else {
        /* {hdr, bw, freq} at the default levels (KGSL gen8_gmu_notify_slumber); bw = bus | 0xFFFF0000 as ARCHITECTURE 4.17 P1
         * writes it: the slumber sequence drops every GMU vote, an AB release adds nothing. */
        const uint32_t payload[2]={A830_HFI_BW_NO_AB|bus,level};
        result=transact(A830_HFI_H2F_PREPARE_SLUMBER,payload,2,nullptr,A830_HFI_H2F_PREPARE_SLUMBER,0,false);
        if(result==kIOReturnSuccess)started_=false;
    }
    unlock();
    return result;
}

IOReturn A830Hfi::featureCtrl(uint32_t feature,uint32_t enable,uint32_t data,A830HfiAck *ack)
{
    const uint32_t payload[3]={feature,enable,data};
    lock();
    const IOReturn result=transact(A830_HFI_H2F_FEATURE_CTRL,payload,3,ack,A830_HFI_H2F_FEATURE_CTRL,0,false);
    unlock();
    return result;
}

IOReturn A830Hfi::sendAcd(const A830VoteTables &tables)
{
    lock();
    const IOReturn result=acdLocked(tables);
    unlock();
    return result;
}

IOReturn A830Hfi::getValue(uint32_t type,uint32_t subtype,uint32_t *value)
{
    const uint32_t payload[2]={type,subtype};
    A830HfiAck ack;
    lock();
    const IOReturn result=transact(A830_HFI_H2F_GET_VALUE,payload,2,&ack,A830_HFI_H2F_GET_VALUE,0,false);
    unlock();
    if(result==kIOReturnSuccess && value)*value=ack.v5?ack.value:(ack.dwords>2?ack.words[2]:0);
    return result;
}

IOReturn A830Hfi::setValue(uint32_t type,uint32_t subtype,uint32_t data)
{
    const uint32_t payload[3]={type,subtype,data};
    lock();
    const IOReturn result=transact(A830_HFI_H2F_SET_VALUE,payload,3,nullptr,A830_HFI_H2F_SET_VALUE,0,false);
    unlock();
    return result;
}

IOReturn A830Hfi::drainDebug()
{
    lock();
    const IOReturn result=ready_ && shared_?drainLocked(A830_HFI_QUEUE_ID_DBG,0):kIOReturnNotReady;
    unlock();
    return result;
}

/* ---- late drain (annibale) ------------------------------------------------------------------------------------------ */

/* annibale's late poll (K/redwood_gpu_dispatch.c:166-178 around adreno8_hfi_poll): rounds 100 ms apart; each one clears
 * GMU2HOST_INTR_INFO & (MSGQ | DBGQ), ends the drain at a CM3 fault or an NMI (nothing more will come), and empties the msg
 * and dbg queues. What it finds is recorded only; an F2H_MSG_ERR (the report waited for) or a corrupt queue ends it. */
uint32_t A830Hfi::drainLateLocked(uint32_t microseconds)
{
    if(!ready_ || !shared_ || late_done_)return 0;
    late_done_=true;
    ++stats_.late_drains;
    uint32_t drained=0;
    /* A round now and one after each 100 ms step: 31 rounds cover the 3 s. */
    const uint32_t steps=microseconds/A830HfiLateDrainStepUs;
    for(uint32_t round=0;;++round) {
        ++stats_.late_rounds;
        const uint32_t info=rd(A8XX_GMUCX_GMU2HOST_INTR_INFO);
        stats_.last_info=info;
        if(info&PollClear)wr(A8XX_GMUCX_GMU2HOST_INTR_CLR,info&PollClear);
        if((info&A830_GMU2HOST_CM3_FAULT) || (rd(A8XX_GMUCX_CM3_FW_INIT_RESULT)&A830_GMU_FW_INIT_NMI_MASK))break;
        bool stop=false;
        const unsigned queues[2]={A830_HFI_QUEUE_ID_MSG,A830_HFI_QUEUE_ID_DBG};
        for(unsigned queue:queues) {
            Message message;
            int popped;
            while((popped=pop(queue,&message))>0) {
                ++drained;++stats_.late_messages;
                const uint32_t hdr=message.words[0];
                if(A830_HFI_HDR_TYPE(hdr)==A830_HFI_MSG_ACK) {
                    /* An answer after the wait ended: the GMU reads these queues, it was only late. */
                    ++stats_.late_acks;first_ack_=true;
                } else if(A830_HFI_HDR_ID(hdr)==A830_HFI_F2H_ERR) {
                    ++stats_.late_errors;
                    for(unsigned i=0;i<18;++i)stats_.late_err[i]=i<message.dwords?message.words[i]:0;
                    stop=true;
                }
            }
            if(popped<0) {++stats_.malformed;stop=true;}
        }
        if(stop || round>=steps)break;
        io_.sleep(io_.context,A830HfiLateDrainStepUs);
    }
    return drained;
}

uint32_t A830Hfi::drainLate(uint32_t microseconds)
{
    if(!adreno830_annibale())return 0;
    lock();
    const uint32_t drained=drainLateLocked(microseconds);
    unlock();
    return drained;
}


/* Input: hakios/devices/ace6/gpu/HfiProtocol.h */
/* SPDX-License-Identifier: MIT */
#include <stdint.h>
typedef struct {void *cookie;int (*read)(void *,uint32_t,uint32_t *);int (*write)(void *,uint32_t,uint32_t);uint64_t (*now)(void *);int (*delay)(void *,uint32_t);} Ace6HfiOps;
typedef struct {uint32_t phase,rc,sent,acks,step,reason,hdr,value,expected,io_failed,locks,timeouts,status[10],raw_acks,stale_acks;
 uint32_t vote_enabled,vote_level,vote_bus,vote_khz,votes,vote_header,gx_vote,dep_vote;} Ace6HfiReport;
#ifdef __cplusplus
extern "C" {
#endif
int hakios_ace6_gpu_hfi_tables_prepare(void);
const void *hakios_ace6_gpu_hfi_tables(void);
int hakios_ace6_gpu_hfi_memory_enable(void);
int hakios_ace6_gpu_hfi_initial_vote_enable(void);
int hakios_ace6_gpu_hfi_bind(const Ace6HfiOps *);
int hakios_ace6_gpu_hfi_can_return(void);
int hakios_ace6_gpu_hfi_prepare_return(void);
int hakios_ace6_gpu_hfi_initialize(void *,uint32_t);
int hakios_ace6_gpu_hfi_run(void);
void hakios_ace6_gpu_hfi_stop(void);
const Ace6HfiReport *hakios_ace6_gpu_hfi_report(void);
#ifdef __cplusplus
}
#endif

/* SPDX-License-Identifier: MIT */

static A830Hfi a6hfi;
static Ace6HfiOps a6h_ops;
static Ace6HfiReport a6h_report;
extern "C" int hakios_ace6_gpu_hfi_initial_vote_enable(void)
{if(__atomic_load_n(&a6h_report.phase,__ATOMIC_ACQUIRE)!=0)return -1;a6h_report.vote_enabled=1;return 0;}
extern "C" const Ace6HfiReport *hakios_ace6_gpu_hfi_report(void){return &a6h_report;}
extern "C" int hakios_ace6_gpu_hfi_can_return(void)
{const uint32_t p=__atomic_load_n(&a6h_report.phase,__ATOMIC_ACQUIRE);return (p==0||p==2)&&!a6h_report.locks;}
extern "C" int hakios_ace6_gpu_hfi_prepare_return(void)
{uint32_t p=0;return (__atomic_compare_exchange_n(&a6h_report.phase,&p,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)||p==2)&&!a6h_report.locks;}
static uint32_t a6h_read(void *,uint32_t dw)
{
 uint32_t v=UINT32_MAX;if(a6h_report.io_failed)return v;
 if(a6h_ops.read(a6h_ops.cookie,0x3d00000u+4*dw,&v))a6h_report.io_failed=1;return v;
}
static void a6h_write(void *,uint32_t dw,uint32_t v)
{if(!a6h_report.io_failed&&a6h_ops.write(a6h_ops.cookie,0x3d00000u+4*dw,v))a6h_report.io_failed=1;}
static void a6h_sleep(void *,uint32_t us){if(a6h_ops.delay(a6h_ops.cookie,us))a6h_report.io_failed=1;}
static uint64_t a6h_now(void *){return a6h_ops.now(a6h_ops.cookie);}
/* This private object has exactly one owning diagnostic thread. These hooks
 * assert its non-reentrant discipline; they are not a shared-driver mutex. */
static void a6h_lock(void *){if(a6h_report.locks++)a6h_report.io_failed=1;}
static void a6h_unlock(void *){if(a6h_report.locks!=1)a6h_report.io_failed=1;else --a6h_report.locks;}
static bool a6h_faulted(void *){return a6h_report.io_failed!=0;}
extern "C" int hakios_ace6_gpu_hfi_bind(const Ace6HfiOps *o)
{
 if(!o||!o->read||!o->write||!o->now||!o->delay||!hakios_ace6_gpu_hfi_tables())return -1;
 uint32_t phase=0;if(!__atomic_compare_exchange_n(&a6h_report.phase,&phase,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
 a6h_ops=*o;A830HfiIo io={nullptr,a6h_read,a6h_write,a6h_sleep,a6h_now,a6h_lock,a6h_unlock,a6h_faulted};a6hfi.setIo(io);return 0;
}
extern "C" int hakios_ace6_gpu_hfi_initialize(void *shared,uint32_t version)
{
 if(version!=0x20070001||a6h_report.phase!=1||!shared||((uintptr_t)shared&3))return -1;
 const IOReturn rc=a6hfi.init(static_cast<volatile uint32_t *>(shared),0x60008000,A830HfiLayoutLinux);
 a6h_report.rc=(uint32_t)rc;return rc? -1:0;
}
extern "C" int hakios_ace6_gpu_hfi_run(void)
{
 if(a6h_report.phase!=1)return -1;
 const auto *tables=static_cast<const A830VoteTables *>(hakios_ace6_gpu_hfi_tables());if(!tables)return -1;
 /* Modes 9/10 keep five ACKs. Mode 11 adds exactly one initial vote through
  * the unchanged pinned start() body; its indices come from the board table.
  * No OOB, direct GX rail/control write, CP command or publication occurs. */
 uint8_t level=A830HfiNoVote,bus=A830HfiNoVote;
 if(a6h_report.vote_enabled){
  level=tables->initial;
  if(tables->gx_count<2||tables->gx_count>A830VotesMaxGx||!tables->levels||tables->levels>Adreno830LevelMax||
     tables->ddr_levels<2||tables->ddr_levels>A830VotesMaxDdr||!level||level>=tables->gx_count||level>tables->levels||!tables->gx[level].khz||
     tables->gx[level].khz!=tables->level[level-1].khz||!tables->level[level-1].bus||
     tables->level[level-1].bus>=tables->ddr_levels){a6h_report.rc=(uint32_t)kIOReturnBadArgument;__atomic_store_n(&a6h_report.phase,4,__ATOMIC_RELEASE);return -1;}
  bus=tables->level[level-1].bus;a6h_report.vote_level=level;a6h_report.vote_bus=bus;
  a6h_report.vote_khz=tables->gx[level].khz;a6h_report.gx_vote=tables->gx[level].vote;a6h_report.dep_vote=tables->gx[level].dep;
 }
 const A830HfiStartOptions options={0,level,bus,0,0x20070001};
 const IOReturn rc=a6hfi.start(*tables,options);const auto &s=a6hfi.stats();const auto &f=a6hfi.failure();
 a6h_report.rc=(uint32_t)rc;a6h_report.sent=s.sent;a6h_report.raw_acks=s.acks;a6h_report.stale_acks=s.stale_acks;
 a6h_report.acks=s.acks>=s.stale_acks?s.acks-s.stale_acks:0;a6h_report.timeouts=s.timeouts;
 a6h_report.votes=s.votes;a6h_report.vote_header=a6hfi.header(A830HfiM9Vote);
 a6h_report.step=f.step;a6h_report.reason=f.reason;a6h_report.hdr=f.hdr;a6h_report.value=f.value;a6h_report.expected=f.expect;
 for(unsigned n=0;n<10;++n)a6h_report.status[n]=a6hfi.status(n);
 const unsigned messages[]={1,2,5,6,8};bool matched=true;for(unsigned n=0;n<5;++n)if(a6h_report.status[messages[n]])matched=false;
 const unsigned expected=a6h_report.vote_enabled?6:5;
 if(a6h_report.vote_enabled&&a6h_report.status[A830HfiM9Vote])matched=false;
 if(rc||a6h_report.io_failed||s.sent!=expected||a6h_report.acks!=expected||s.votes!=(a6h_report.vote_enabled?1u:0u)||!matched){__atomic_store_n(&a6h_report.phase,4,__ATOMIC_RELEASE);return -1;}
 __atomic_store_n(&a6h_report.phase,3,__ATOMIC_RELEASE);return 0;
}
extern "C" void hakios_ace6_gpu_hfi_stop(void)
{if(a6h_report.phase==0)return;a6hfi.stop();__atomic_store_n(&a6h_report.phase,2,__ATOMIC_RELEASE);}
