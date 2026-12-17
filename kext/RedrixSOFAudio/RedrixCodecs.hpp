// RedrixCodecs.hpp - register maps and initialisation tables for the two
// codec families on the Redrix board.
//
//   RT5682S  @ I2C 0x1A : headset codec            (16-bit reg / 16-bit val)
//   4x MAX98390 (0x3A/0x3B/0x38/0x39) : speaker amps (16-bit reg / 8-bit val)
//
// All values are transcribed from the upstream Linux drivers used by this
// very board (sound/soc/codecs/rt5682s.c, max98390.c - copies in refs/) and
// from the ACPI SSDT _DSD (r0_calib / temperature_calib / v/i-sense slots).

#ifndef RedrixCodecs_hpp
#define RedrixCodecs_hpp

#include <stdint.h>

struct RedrixRegVal { uint16_t reg; uint16_t val; };

// ===========================================================================
// RT5682S
// ===========================================================================
#define RT5682S_REG_RESET                 0x0000
#define RT5682S_REG_DEVICE_ID             0x00FF
#define RT5682S_REG_HP_CTRL_1             0x0002
#define RT5682S_REG_HP_CTRL_2             0x0003
#define RT5682S_REG_I2C_CTRL              0x0008
#define RT5682S_REG_CBJ_CTRL_1            0x0010
#define RT5682S_REG_CBJ_CTRL_2            0x0011
#define RT5682S_REG_CBJ_CTRL_5            0x0014
#define RT5682S_REG_CBJ_CTRL_6            0x0015
#define RT5682S_REG_DAC1_DIG_VOL          0x0019
#define RT5682S_REG_STO1_ADC_MIXER        0x0026
#define RT5682S_REG_AD_DA_MIXER           0x0029
#define RT5682S_REG_STO1_DAC_MIXER        0x002A
#define RT5682S_REG_A_DAC1_MUX            0x002B
#define RT5682S_REG_CAL_REC               0x0044
#define RT5682S_REG_PWR_DIG_1             0x0061
#define RT5682S_REG_PWR_DIG_2             0x0062
#define RT5682S_REG_PWR_ANLG_1            0x0063
#define RT5682S_REG_PWR_ANLG_2            0x0064
#define RT5682S_REG_PWR_ANLG_3            0x0065
#define RT5682S_REG_CLK_DET               0x006B
#define RT5682S_REG_I2S1_SDP              0x0070
#define RT5682S_REG_ADDA_CLK_1            0x0073
#define RT5682S_REG_TDM_CTRL              0x0079
#define RT5682S_REG_TDM_ADDA_CTRL_2       0x007B
#define RT5682S_REG_TDM_TCON_CTRL_1       0x007E
#define RT5682S_REG_GLB_CLK               0x0080
#define RT5682S_REG_DEPOP_1               0x008E
#define RT5682S_REG_HP_CHARGE_PUMP_2      0x0091
#define RT5682S_REG_MICBIAS_2             0x0094
#define RT5682S_REG_PLL_CTRL_3            0x009A
#define RT5682S_REG_PLL_CTRL_4            0x009B
#define RT5682S_REG_PLL_CTRL_6            0x009D
#define RT5682S_REG_PLL_CTRL_7            0x009E
#define RT5682S_REG_RC_CLK_CTRL           0x009F
#define RT5682S_REG_I2S2_M_CLK_CTRL_1     0x00A0
#define RT5682S_REG_IRQ_CTRL_2            0x00B7
#define RT5682S_REG_GPIO_CTRL_1           0x00C0
#define RT5682S_REG_4BTN_IL_CMD_4         0x00E5
#define RT5682S_REG_4BTN_IL_CMD_5         0x00E6
#define RT5682S_REG_4BTN_IL_CMD_6         0x00E7
#define RT5682S_REG_4BTN_IL_CMD_7         0x00E8
#define RT5682S_REG_AJD1_CTRL             0x00F0
#define RT5682S_REG_VREF_REC_OP_FB_CAP_CTRL_1 0x0117
#define RT5682S_REG_VREF_REC_OP_FB_CAP_CTRL_2 0x0118
#define RT5682S_REG_DIG_IN_CTRL_1         0x0132
#define RT5682S_REG_CHOP_DAC_2            0x013A
#define RT5682S_REG_CHOP_ADC              0x013B
#define RT5682S_REG_HP_LOGIC_CTRL_2       0x01DB
#define RT5682S_REG_HP_CALIB_CTRL_1       0x01DE
#define RT5682S_REG_HP_CALIB_CTRL_2       0x01DF
#define RT5682S_REG_HP_CALIB_CTRL_9       0x01E6
#define RT5682S_REG_HP_CALIB_ST_1         0x01EA
#define RT5682S_REG_SAR_IL_CMD_1          0x0210
#define RT5682S_REG_SAR_IL_CMD_2          0x0211
#define RT5682S_REG_SAR_IL_CMD_3          0x0212
#define RT5682S_REG_BIAS_CUR_CTRL_11      0x0610
#define RT5682S_REG_BIAS_CUR_CTRL_12      0x0611
#define RT5682S_REG_HP_AMP_DET_CTL_1      0x3B00

// patch_list[]  (rt5682s.c:50-63)
static const struct RedrixRegVal rt5682s_patch_list[] = {
    { RT5682S_REG_I2C_CTRL,                    0x0007 },
    { RT5682S_REG_DIG_IN_CTRL_1,               0x0000 },
    { RT5682S_REG_CHOP_DAC_2,                  0x2020 },
    { RT5682S_REG_VREF_REC_OP_FB_CAP_CTRL_2,   0x0101 },
    { RT5682S_REG_VREF_REC_OP_FB_CAP_CTRL_1,   0x80C0 },
    { RT5682S_REG_HP_CALIB_CTRL_9,             0x0002 },
    { RT5682S_REG_DEPOP_1,                     0x0000 },
    { RT5682S_REG_HP_CHARGE_PUMP_2,            0x3C15 },
    { RT5682S_REG_DAC1_DIG_VOL,                0xFEFE },
    { RT5682S_REG_SAR_IL_CMD_2,                0xAC00 },
    { RT5682S_REG_SAR_IL_CMD_3,                0x024C },
    { RT5682S_REG_CBJ_CTRL_6,                  0x0804 },
};

// rt5682s_calibrate() (rt5682s.c:3008-3049)
static const struct RedrixRegVal rt5682s_calib_pre[] = {
    { RT5682S_REG_PWR_ANLG_1,      0xAA80 },
    { RT5682S_REG_PWR_ANLG_1,      0xFA80 },
    { RT5682S_REG_PWR_DIG_1,       0x01C0 },
    { RT5682S_REG_MICBIAS_2,       0x0380 },
    { RT5682S_REG_GLB_CLK,         0x8000 },
    { RT5682S_REG_ADDA_CLK_1,      0x1001 },
    { RT5682S_REG_CHOP_DAC_2,      0x3030 },
    { RT5682S_REG_CHOP_ADC,        0xB000 },
    { RT5682S_REG_STO1_ADC_MIXER,  0x686C },
    { RT5682S_REG_CAL_REC,         0x5151 },
    { RT5682S_REG_HP_CALIB_CTRL_2, 0x0321 },
    { RT5682S_REG_HP_LOGIC_CTRL_2, 0x0004 },
    { RT5682S_REG_HP_CALIB_CTRL_1, 0x7C00 },
    { RT5682S_REG_HP_CALIB_CTRL_1, 0xFC00 },
};

static const struct RedrixRegVal rt5682s_calib_post[] = {
    { RT5682S_REG_MICBIAS_2,       0x0180 },
    { RT5682S_REG_CAL_REC,         0x5858 },
    { RT5682S_REG_STO1_ADC_MIXER,  0xC0C4 },
    { RT5682S_REG_HP_CALIB_CTRL_2, 0x0320 },
    { RT5682S_REG_PWR_DIG_1,       0x00C0 },
    { RT5682S_REG_PWR_ANLG_1,      0x0800 },
    { RT5682S_REG_GLB_CLK,         0x0000 },
};

// ===========================================================================
// MAX98390
// ===========================================================================
#define MAX98390_REG_SOFTWARE_RESET            0x2000
#define MAX98390_REG_CLK_MON                   0x2012
#define MAX98390_REG_DAT_MON                   0x2014
#define MAX98390_REG_PCM_RX_EN_A               0x201B
#define MAX98390_REG_PCM_RX_EN_B               0x201C
#define MAX98390_REG_PCM_TX_EN_A               0x201D
#define MAX98390_REG_PCM_TX_EN_B               0x201E
#define MAX98390_REG_PCM_TX_HIZ_CTRL_A         0x201F
#define MAX98390_REG_PCM_TX_HIZ_CTRL_B         0x2020
#define MAX98390_REG_PCM_CH_SRC_1              0x2021
#define MAX98390_REG_PCM_CH_SRC_2              0x2022
#define MAX98390_REG_PCM_MODE_CFG              0x2024
#define MAX98390_REG_PCM_MASTER_MODE           0x2025
#define MAX98390_REG_PCM_CLK_SETUP             0x2026
#define MAX98390_REG_PCM_SR_SETUP              0x2027
#define MAX98390_REG_AMP_EN                    0x203A
#define MAX98390_REG_PWR_GATE_CTL              0x2050
#define MAX98390_REG_ENV_TRACK_VOUT_HEADROOM   0x2076
#define MAX98390_REG_BOOST_BYPASS1             0x207C
#define MAX98390_REG_FET_SCALING3              0x2081
#define MAX98390_REG_ROOM_TEMPERATURE_BYTE0    0x2390
#define MAX98390_REG_ROOM_TEMPERATURE_BYTE1    0x2391
#define MAX98390_REG_RECIP_RDC_ROOM_BYTE0      0x2392
#define MAX98390_REG_RECIP_RDC_ROOM_BYTE1      0x2393
#define MAX98390_REG_RECIP_RDC_ROOM_BYTE2      0x2394
#define MAX98390_REG_DSM_VOL_ENA               0x23B9
#define MAX98390_REG_DSM_VOL_CTRL              0x23BA
#define MAX98390_REG_GLOBAL_EN                 0x23FF
#define MAX98390_REG_REV_ID                    0x24FF

#define MAX98390_AMP_EN_MASK        0x01
#define MAX98390_GLOBAL_EN_MASK     0x01
#define MAX98390_CHANSZ_MASK        (0x3 << 6)
#define MAX98390_CHANSZ_32          (0x3 << 6)
// PCM interface format (PCM_MODE_CFG bits 5:3, max98390.h FORMAT_SHIFT = 3).
// SSP1-Codec link is DSP_B -> TDM_MODE0; reset default is FORMAT=0 (I2S),
// which decodes nothing from a DSP_B 4-slot TDM stream.
#define MAX98390_FORMAT_MASK        (0x7 << 3)
#define MAX98390_FORMAT_TDM_MODE0   (0x3 << 3)   // SND_SOC_DAIFMT_DSP_B
// PCM_MASTER_MODE bits 1:0: 0 = slave (BCLK/LRCLK consumer, CBC_CFC)
#define MAX98390_MASTER_MODE_MASK   0x03
#define MAX98390_MASTER_MODE_SLAVE  0x00
#define MAX98390_SR_MASK            0x0F
#define MAX98390_SR_48000           0x08
#define MAX98390_BSEL_MASK          0x0F
// 2 channels x 32 bit = 64 BCLK/LRCLK -> BSEL 4 (register default)
#define MAX98390_BSEL_64BCLK        4
// 4 TDM slots x 32 bit = 128 BCLK/LRCLK -> BSEL 6  (ADL topology: SSP1-Codec)
#define MAX98390_BSEL_128BCLK       6
// TDM: 4 slots x 32 bit, all amps receive RX slots 0+1, each drives one TX slot
#define MAX98390_TDM_SLOTS          4
#define MAX98390_TDM_SLOT_WIDTH     32
#define MAX98390_TDM_RX_MASK        0x03
#define MAX98390_RX_CH_SRC_SHIFT    0
#define MAX98390_RX_CH_SRC_LEFT     0x00
#define MAX98390_RX_CH_SRC_RIGHT    0x01

// static init (max98390.c: max98390_init_regs, 857-911)
static const struct RedrixRegVal max98390_init_regs[] = {
    { MAX98390_REG_CLK_MON,                 0x6F },
    { MAX98390_REG_DAT_MON,                 0x00 },
    { MAX98390_REG_PWR_GATE_CTL,            0x00 },
    { MAX98390_REG_PCM_RX_EN_A,             0x03 },
    { MAX98390_REG_ENV_TRACK_VOUT_HEADROOM, 0x0E },
    { MAX98390_REG_BOOST_BYPASS1,           0x46 },
    { MAX98390_REG_FET_SCALING3,            0x03 },
};

// one amplifier, as described by the SSDT _DSD (+ the ADL machine driver's
// per-amp TDM slot: sof_maxim_common.c max_98390_tdm_mask[])
struct RedrixAmp {
    uint16_t    i2cAddr;
    const char *name;
    uint32_t    r0Calib;        // maxim,r0_calib
    uint16_t    tempCalib;      // maxim,temperature_calib
    uint8_t     vmonSlot;       // maxim,vmon-slot-no
    uint8_t     imonSlot;       // maxim,imon-slot-no
    uint8_t     rxChSrc;        // Left/Right channel select (PCM_CH_SRC_1)
    uint8_t     txSlotMask;     // TDM TX (sense) slot mask: 0x01/0x02/0x04/0x08
};

static const struct RedrixAmp redrix_amps[] = {
    // addr  name             r0_calib    temp    vmon imon ch                         tx
    { 0x3A, "Woofer Right",  0x0007B6B8, 0x048E, 0,   1,   MAX98390_RX_CH_SRC_RIGHT, 0x01 }, // MXW0
    { 0x3B, "Woofer Left",   0x0007B6B8, 0x048E, 1,   0,   MAX98390_RX_CH_SRC_LEFT,  0x02 }, // MXW1
    { 0x38, "Tweeter Right", 0x0008E291, 0x048E, 2,   3,   MAX98390_RX_CH_SRC_RIGHT, 0x04 }, // MXW2
    { 0x39, "Tweeter Left",  0x0008B703, 0x048E, 3,   2,   MAX98390_RX_CH_SRC_LEFT,  0x08 }, // MXW3
};
#define REDRIX_NUM_AMPS (sizeof(redrix_amps) / sizeof(redrix_amps[0]))

#endif // RedrixCodecs_hpp
