// Host-side validation of the Redrix IPC/codec headers.
//     make -C tests/host && ./tests/host/test_ipc

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "../../kext/RedrixSOFAudio/SofIpc.hpp"
#include "../../kext/RedrixSOFAudio/RedrixCodecs.hpp"

static int g_fail = 0;

#define CHECK(cond) do {                                                   \
    if (!(cond)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);  \
                   g_fail++; }                                             \
} while (0)

#define CHECK_EQ(a, b) do {                                                \
    unsigned long long _a = (unsigned long long)(a);                       \
    unsigned long long _b = (unsigned long long)(b);                       \
    if (_a != _b) { printf("FAIL %s:%d  %s = 0x%llx, expected 0x%llx\n",   \
        __FILE__, __LINE__, #a, _a, _b); g_fail++; }                       \
} while (0)

static void test_layout(void)
{
    printf("sizeof(sof_ipc_comp_host)      = %zu\n", sizeof(struct sof_ipc_comp_host));
    printf("sizeof(sof_ipc_comp_dai)       = %zu\n", sizeof(struct sof_ipc_comp_dai));
    printf("sizeof(sof_ipc_buffer)         = %zu\n", sizeof(struct sof_ipc_buffer));
    printf("sizeof(sof_ipc_pipe_new)       = %zu\n", sizeof(struct sof_ipc_pipe_new));
    printf("sizeof(sof_ipc_dai_ssp_params) = %zu\n", sizeof(struct sof_ipc_dai_ssp_params));
    printf("sizeof(sof_ipc_dai_dmic_params)= %zu\n", sizeof(struct sof_ipc_dai_dmic_params));
    printf("sizeof(sof_ipc_dai_config)     = %zu, union offset = %zu\n",
           sizeof(struct sof_ipc_dai_config), offsetof(struct sof_ipc_dai_config, u));

    CHECK_EQ(sizeof(struct sof_ipc_hdr), 4);
    CHECK_EQ(sizeof(struct sof_ipc_cmd_hdr), 8);
    CHECK_EQ(sizeof(struct sof_ipc_comp_host), 76);
    CHECK_EQ(sizeof(struct sof_ipc_comp_dai), 80);
    CHECK_EQ(sizeof(struct sof_ipc_buffer), 44);
    CHECK_EQ(sizeof(struct sof_ipc_pipe_new), 48);
    CHECK_EQ(sizeof(struct sof_ipc_pipe_ready), 12);
    CHECK_EQ(sizeof(struct sof_ipc_pipe_comp_connect), 16);
    CHECK_EQ(sizeof(struct sof_ipc_dai_ssp_params), 60);
    CHECK_EQ(sizeof(struct sof_ipc_dai_dmic_pdm_ctrl), 24);
    CHECK_EQ(sizeof(struct sof_ipc_dai_dmic_params), 164);
    CHECK_EQ(sizeof(struct sof_ipc_dai_config), 216);
    CHECK_EQ(sizeof(struct sof_ipc_host_buffer), 28);
    CHECK_EQ(sizeof(struct sof_ipc_stream_params), 84);
    CHECK_EQ(sizeof(struct sof_ipc_pcm_params), 108);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u), 52);

    // field offsets inside sof_ipc_dai_config (what the DSP parses)
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, type), 8);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, dai_index), 12);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, format), 16);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, group_id), 18);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, flags), 19);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.reserved1), 52 + 4);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.mclk_id), 52 + 6);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.mclk_rate), 52 + 8);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.fsync_rate), 52 + 12);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.bclk_rate), 52 + 16);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.tdm_slots), 52 + 20);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.rx_slots), 52 + 24);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.tx_slots), 52 + 28);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.sample_valid_bits), 52 + 32);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.ssp.clks_control), 52 + 48);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.dmic.pdm[0]), 52 + 68);
    CHECK_EQ(offsetof(struct sof_ipc_dai_config, u.dmic.pdm[1]), 52 + 68 + 24);

    // PCM_PARAMS offsets
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, comp_id), 8);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params), 24);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.buffer), 28);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.buffer.phy_addr), 32);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.direction), 56);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.frame_fmt), 60);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.rate), 68);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.stream_tag), 72);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.host_period_bytes), 80);
    CHECK_EQ(offsetof(struct sof_ipc_pcm_params, params.no_stream_position), 84);
}

static void test_topology_messages(void)
{
    struct sof_ipc_pipe_new pn;
    sof_pipe_new_init(&pn, 10, 1, 13);
    CHECK_EQ(pn.hdr.size, 48);
    CHECK_EQ(pn.hdr.cmd, 0x30100000);
    CHECK_EQ(pn.comp_id, 10);
    CHECK_EQ(pn.pipeline_id, 1);
    CHECK_EQ(pn.sched_id, 13);
    CHECK_EQ(pn.period, 1000);
    CHECK_EQ(pn.time_domain, 1);

    struct sof_ipc_buffer b;
    sof_buffer_new_init(&b, 12, 1, 19200);
    CHECK_EQ(b.comp.hdr.size, 44);
    CHECK_EQ(b.comp.hdr.cmd, 0x30200000);
    CHECK_EQ(b.comp.type, 12);
    CHECK_EQ(b.size, 19200);
    CHECK_EQ(b.caps, 0x71);

    struct sof_ipc_comp_host h;
    sof_comp_host_init(&h, 11, 1, SOF_IPC_STREAM_PLAYBACK, SOF_IPC_FRAME_S16_LE);
    CHECK_EQ(h.comp.hdr.size, 76);
    CHECK_EQ(h.comp.hdr.cmd, 0x30010000);
    CHECK_EQ(h.comp.type, 1);
    CHECK_EQ(h.config.hdr.size, 36);
    CHECK_EQ(h.config.periods_sink, 2);
    CHECK_EQ(h.config.periods_source, 0);
    CHECK_EQ(h.direction, 0);

    struct sof_ipc_comp_dai d;
    sof_comp_dai_init(&d, 13, 1, SOF_IPC_STREAM_PLAYBACK, SOF_DAI_INTEL_SSP, 1, SOF_IPC_FRAME_S32_LE);
    CHECK_EQ(d.comp.hdr.size, 80);
    CHECK_EQ(d.comp.type, 2);
    CHECK_EQ(d.config.periods_sink, 0);
    CHECK_EQ(d.config.periods_source, 2);
    CHECK_EQ(d.dai_index, 1);
    CHECK_EQ(d.type, 1);

    struct sof_ipc_pipe_comp_connect c;
    sof_comp_connect_init(&c, 11, 12);
    CHECK_EQ(c.hdr.size, 16);
    CHECK_EQ(c.hdr.cmd, 0x30030000);
    CHECK_EQ(c.source_id, 11);
    CHECK_EQ(c.sink_id, 12);

    struct sof_ipc_pipe_ready r;
    sof_pipe_ready_init(&r, 10);
    CHECK_EQ(r.hdr.size, 12);
    CHECK_EQ(r.hdr.cmd, 0x30130000);

    struct sof_ipc_pm_ctx_restore pm;
    sof_pm_ctx_restore_init(&pm);
    CHECK_EQ(pm.hdr.size, 12);
    CHECK_EQ(pm.hdr.cmd, 0x40020000);
}

static void test_dai_config(void)
{
    // ---- SSP0 : RT5682S, values from the ADL topology hw_config ----------
    struct sof_ipc_dai_config s0;
    sof_dai_config_ssp_init(&s0, 0, SOF_DAI_FMT_I2S | SOF_DAI_FMT_CBC_CFC);
    s0.u.ssp.mclk_rate = 19200000;
    s0.u.ssp.fsync_rate = 48000;
    s0.u.ssp.bclk_rate = 2400000;
    s0.u.ssp.tdm_slots = 2;
    s0.u.ssp.rx_slots = 3;
    s0.u.ssp.tx_slots = 3;
    s0.u.ssp.sample_valid_bits = 24;
    s0.u.ssp.tdm_slot_width = 25;
    s0.u.ssp.mclk_direction = 1;
    s0.u.ssp.clks_control = SOF_SSP_CLKCTRL_BCLK_ES;

    CHECK_EQ(s0.hdr.size, 216);
    CHECK_EQ(s0.hdr.cmd, 0x80010000);
    CHECK_EQ(s0.type, 1);
    CHECK_EQ(s0.dai_index, 0);
    CHECK_EQ(s0.format, 0x4001);
    CHECK_EQ(s0.flags, 1);
    CHECK_EQ(s0.u.ssp.clks_control, 0x80);

    // ---- SSP1 : 4x MAX98390, 4-slot TDM ---------------------------------
    struct sof_ipc_dai_config s1;
    sof_dai_config_ssp_init(&s1, 1, SOF_DAI_FMT_DSP_B | SOF_DAI_FMT_CBC_CFC);
    s1.u.ssp.mclk_rate = 19200000;
    s1.u.ssp.fsync_rate = 48000;
    s1.u.ssp.bclk_rate = 6144000;
    s1.u.ssp.tdm_slots = 4;
    s1.u.ssp.rx_slots = 15;
    s1.u.ssp.tx_slots = 3;
    s1.u.ssp.sample_valid_bits = 32;
    s1.u.ssp.tdm_slot_width = 32;
    s1.u.ssp.mclk_direction = 1;
    s1.u.ssp.clks_control = 0;

    CHECK_EQ(s1.format, 0x4005);
    CHECK_EQ(s1.dai_index, 1);
    CHECK_EQ(s1.u.ssp.tdm_slots, 4);
    CHECK_EQ(s1.u.ssp.bclk_rate, 48000u * 32u * 4u);

    // byte-level: bytes 16..19 must be format(LE16) | group<<16 | flags<<24
    unsigned char *p = (unsigned char *)&s0;
    CHECK_EQ(p[16], 0x01);
    CHECK_EQ(p[17], 0x40);
    CHECK_EQ(p[18], 0x00);
    CHECK_EQ(p[19], 0x01);

    // ---- DMIC -----------------------------------------------------------
    struct sof_ipc_dai_config dm;
    sof_dai_config_dmic_init(&dm);
    dm.u.dmic.driver_ipc_version = 1;
    dm.u.dmic.pdmclk_min = 2400000;
    dm.u.dmic.pdmclk_max = 4800000;
    dm.u.dmic.fifo_fs = 48000;
    dm.u.dmic.fifo_bits = 32;
    dm.u.dmic.fifo_bits_b = 32;
    dm.u.dmic.duty_min = 40;
    dm.u.dmic.duty_max = 60;
    dm.u.dmic.num_pdm_active = 2;
    dm.u.dmic.wake_up_time = 400;
    dm.u.dmic.pdm[0].id = 0;
    dm.u.dmic.pdm[0].enable_mic_a = 1;
    dm.u.dmic.pdm[0].enable_mic_b = 1;
    dm.u.dmic.pdm[1].id = 1;
    dm.u.dmic.pdm[1].enable_mic_a = 1;
    dm.u.dmic.pdm[1].enable_mic_b = 1;

    CHECK_EQ(dm.hdr.size, 216);
    CHECK_EQ(dm.type, 2);
    CHECK_EQ(dm.format, 6);
    CHECK_EQ(dm.flags, 1);
}

static void test_pcm_params(void)
{
    struct sof_ipc_pcm_params pcm;
    sof_pcm_params_init(&pcm, 11 /*host comp*/, SOF_IPC_STREAM_PLAYBACK,
                        SOF_IPC_FRAME_S16_LE, 1 /*tag*/, 2 /*ch*/, 2 /*bytes*/,
                        0x12345000u, 16 /*pages*/, 65536 /*size*/, 16384 /*period*/);

    CHECK_EQ(pcm.hdr.size, 108);
    CHECK_EQ(pcm.hdr.cmd, 0x60010000u);
    CHECK_EQ(pcm.comp_id, 11);
    CHECK_EQ(pcm.flags, 0);
    CHECK_EQ(pcm.params.hdr.size, 84);
    CHECK_EQ(pcm.params.buffer.hdr.size, 0);
    CHECK_EQ(pcm.params.buffer.phy_addr, 0x12345000u);
    CHECK_EQ(pcm.params.buffer.pages, 16);
    CHECK_EQ(pcm.params.buffer.size, 65536);
    CHECK_EQ(pcm.params.direction, 0);
    CHECK_EQ(pcm.params.frame_fmt, 0);
    CHECK_EQ(pcm.params.buffer_fmt, 0);
    CHECK_EQ(pcm.params.rate, 48000);
    CHECK_EQ(pcm.params.stream_tag, 1);
    CHECK_EQ(pcm.params.channels, 2);
    CHECK_EQ(pcm.params.sample_valid_bytes, 2);
    CHECK_EQ(pcm.params.sample_container_bytes, 2);
    CHECK_EQ(pcm.params.host_period_bytes, 16384);
    CHECK_EQ(pcm.params.no_stream_position, 1);

    // byte view: hdr.size at 0, hdr.cmd at 4, params.hdr.size at 24
    unsigned char *p = (unsigned char *)&pcm;
    CHECK_EQ(p[0], 108);
    CHECK_EQ(p[1], 0);
    CHECK_EQ(p[4], 0x00);
    CHECK_EQ(p[5], 0x00);
    CHECK_EQ(p[6], 0x01);
    CHECK_EQ(p[7], 0x60);
    CHECK_EQ(p[24], 84);
}

static void test_codec_tables(void)
{
    CHECK_EQ(sizeof(rt5682s_patch_list) / sizeof(rt5682s_patch_list[0]), 12);
    CHECK_EQ(rt5682s_patch_list[0].reg, 0x0008);
    CHECK_EQ(rt5682s_patch_list[0].val, 0x0007);
    CHECK_EQ(rt5682s_patch_list[11].reg, 0x0015);
    CHECK_EQ(rt5682s_patch_list[11].val, 0x0804);
    CHECK_EQ(rt5682s_calib_pre[0].val, 0xAA80);
    CHECK_EQ(rt5682s_calib_pre[13].val, 0xFC00);
    CHECK_EQ(rt5682s_calib_post[0].val, 0x0180);

    CHECK_EQ(REDRIX_NUM_AMPS, 4);
    CHECK_EQ(redrix_amps[0].i2cAddr, 0x3A);
    CHECK_EQ(redrix_amps[0].r0Calib, 0x0007B6B8);
    CHECK_EQ(redrix_amps[0].rxChSrc, MAX98390_RX_CH_SRC_RIGHT);
    CHECK_EQ(redrix_amps[1].i2cAddr, 0x3B);
    CHECK_EQ(redrix_amps[2].i2cAddr, 0x38);
    CHECK_EQ(redrix_amps[2].r0Calib, 0x0008E291);
    CHECK_EQ(redrix_amps[3].i2cAddr, 0x39);
    CHECK_EQ(redrix_amps[3].r0Calib, 0x0008B703);
    CHECK_EQ(redrix_amps[3].tempCalib, 0x048E);
    CHECK_EQ(sizeof(max98390_init_regs) / sizeof(max98390_init_regs[0]), 7);
    CHECK_EQ(max98390_init_regs[0].val, 0x6F);
    // PCM_CH_SRC_2 = (i_l_slot << 4 | v_l_slot) = imon*16 + vmon
    CHECK_EQ(redrix_amps[0].imonSlot * 16u + redrix_amps[0].vmonSlot, 0x10);
    CHECK_EQ(redrix_amps[2].imonSlot * 16u + redrix_amps[2].vmonSlot, 0x32);
}

int main(void)
{
    test_layout();
    test_topology_messages();
    test_dai_config();
    test_pcm_params();
    test_codec_tables();

    if (g_fail) {
        printf("\n%d check(s) FAILED\n", g_fail);
        return 1;
    }
    printf("\nall checks passed\n");
    return 0;
}
