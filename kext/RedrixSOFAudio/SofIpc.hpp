// SofIpc.hpp - SOF IPC3 wire structs for the Redrix (Alder Lake) port.
//
// Layouts taken from the BTF of the running Linux kernel (7.0.0-48-generic on
// this Redrix, /sys/kernel/btf/snd_sof + snd_sof_intel_hda_common) - i.e. the
// exact structs that drive this firmware today.  They are kept free of IOKit
// so the same header is compiled into the kext and the host-side unit test.
//
// Sizes verified against that BTF:
//   sof_ipc_hdr                4  (size only)   sof_ipc_cmd_hdr        8
//   sof_ipc_comp_host         76  sof_ipc_comp_dai       80
//   sof_ipc_buffer            44  sof_ipc_pipe_new       48
//   sof_ipc_dai_ssp_params    60  sof_ipc_dai_dmic_params 164
//   sof_ipc_dai_config       216  (union at offset 52)
//   sof_ipc_pcm_params       108  sof_ipc_stream_params   84
//   sof_ipc_host_buffer       28
//
// NOTE: CmlSOFAudio (C1030) assumed an 8-byte nested header
// (sof_ipc_dai_ssp_params 64, dmic 184, host_buffer 32, pcm_params 116, and
// 236-byte DAI_CONFIG).  The kernel driving Redrix uses a 4-byte nested
// `sof_ipc_hdr` (size only), which is what the DSP parses.

#ifndef RedrixSofIpc_hpp
#define RedrixSofIpc_hpp

#include <stdint.h>
#include <stddef.h>

#define SOF_PACKED __attribute__((packed))

// ---------------------------------------------------------------------------
// message headers / reply
//   sof_ipc_hdr     -> nested object header (size only)
//   sof_ipc_cmd_hdr -> top level command header (size + cmd)
// ---------------------------------------------------------------------------
struct sof_ipc_hdr      { uint32_t size; } SOF_PACKED;
struct sof_ipc_cmd_hdr  { uint32_t size; uint32_t cmd; } SOF_PACKED;
struct sof_ipc_reply    { struct sof_ipc_hdr hdr; int32_t error; } SOF_PACKED;

// ---------------------------------------------------------------------------
// IPC command codes, as sent by Linux
// ---------------------------------------------------------------------------
#define SOF_IPC_CMD_TPLG_COMP_NEW       0x30010000u
#define SOF_IPC_CMD_TPLG_COMP_CONNECT   0x30030000u
#define SOF_IPC_CMD_TPLG_PIPE_NEW       0x30100000u
#define SOF_IPC_CMD_TPLG_PIPE_COMPLETE  0x30130000u
#define SOF_IPC_CMD_TPLG_BUFFER_NEW     0x30200000u
#define SOF_IPC_CMD_PM_CTX_RESTORE      0x40020000u
#define SOF_IPC_CMD_STREAM_PCM_PARAMS   0x60010000u
#define SOF_IPC_CMD_STREAM_PCM_FREE     0x60030000u
#define SOF_IPC_CMD_STREAM_TRIG_START   0x60040000u
#define SOF_IPC_CMD_STREAM_TRIG_STOP    0x60050000u
#define SOF_IPC_CMD_DAI_CONFIG          0x80010000u
#define SOF_IPC_CMD_FW_READY            0x70000000u

// ---------------------------------------------------------------------------
// enums used by the topology messages
// ---------------------------------------------------------------------------
enum sof_comp_type {
    SOF_COMP_NONE = 0,
    SOF_COMP_HOST = 1,
    SOF_COMP_DAI = 2,
    SOF_COMP_VOLUME = 5,
    SOF_COMP_MIXER = 6,
    SOF_COMP_MUX = 7,
    SOF_COMP_SRC = 8,
    SOF_COMP_TONE = 10,
    SOF_COMP_BUFFER = 12,
};

enum sof_ipc_frame {
    SOF_IPC_FRAME_S16_LE = 0,
    SOF_IPC_FRAME_S24_4LE = 1,
    SOF_IPC_FRAME_S32_LE = 2,
    SOF_IPC_FRAME_FLOAT = 3,
};

enum sof_ipc_stream_dir {
    SOF_IPC_STREAM_PLAYBACK = 0,
    SOF_IPC_STREAM_CAPTURE = 1,
};

enum sof_ipc_dai_type {
    SOF_DAI_INTEL_NONE = 0,
    SOF_DAI_INTEL_SSP = 1,
    SOF_DAI_INTEL_DMIC = 2,
    SOF_DAI_INTEL_HDA = 3,
    SOF_DAI_INTEL_ALH = 4,
};

enum sof_ipc_pipe_sched_time_domain {
    SOF_TIME_DOMAIN_DMA = 0,
    SOF_TIME_DOMAIN_TIMER = 1,
};

// SOF_DAI_FMT_* (sound/sof/dai.h)
#define SOF_DAI_FMT_I2S         1
#define SOF_DAI_FMT_DSP_A       4
#define SOF_DAI_FMT_DSP_B       5
#define SOF_DAI_FMT_PDM         6
#define SOF_DAI_FMT_NB_NF       (0 << 8)
#define SOF_DAI_FMT_CBP_CFP     (0 << 12)   // codec bclk+fsync provider
#define SOF_DAI_FMT_CBC_CFP     (2 << 12)
#define SOF_DAI_FMT_CBP_CFC     (3 << 12)
#define SOF_DAI_FMT_CBC_CFC     (4 << 12)   // codec bclk+fsync consumer (SSP is master)

#define SOF_DAI_CONFIG_FLAGS_NONE       0
#define SOF_DAI_CONFIG_FLAGS_HW_PARAMS  1

// SOF_DAI_INTEL_SSP_CLKCTRL_* (sound/sof/dai-intel.h)
#define SOF_SSP_CLKCTRL_MCLK_KA      (1u << 2)
#define SOF_SSP_CLKCTRL_BCLK_KA      (1u << 3)
#define SOF_SSP_CLKCTRL_FS_KA        (1u << 4)
#define SOF_SSP_CLKCTRL_BCLK_IDLE_HI (1u << 5)
#define SOF_SSP_CLKCTRL_MCLK_ES      (1u << 6)
#define SOF_SSP_CLKCTRL_BCLK_ES      (1u << 7)   // = 0x80: SSP0 topology token

// SOF memory caps for buffers
#define SOF_MEM_CAPS_RAM    (1u << 0)
#define SOF_MEM_CAPS_HP     (1u << 4)
#define SOF_MEM_CAPS_DMA    (1u << 5)
#define SOF_MEM_CAPS_CACHE  (1u << 6)
#define SOF_BUF_CAPS_DEFAULT (SOF_MEM_CAPS_RAM | SOF_MEM_CAPS_HP | \
                              SOF_MEM_CAPS_DMA | SOF_MEM_CAPS_CACHE)  // 0x71

// ---------------------------------------------------------------------------
// topology components
// ---------------------------------------------------------------------------
struct sof_ipc_comp {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t id;
    uint32_t type;
    uint32_t pipeline_id;
    uint32_t core;
    uint32_t ext_data_length;
} SOF_PACKED;

struct sof_ipc_comp_config {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t periods_sink;
    uint32_t periods_source;
    uint32_t reserved1;
    uint32_t frame_fmt;
    uint32_t xrun_action;
    uint32_t reserved[2];
} SOF_PACKED;

struct sof_ipc_buffer {
    struct sof_ipc_comp comp;
    uint32_t size;
    uint32_t caps;
    uint32_t flags;
    uint32_t reserved;
} SOF_PACKED;

struct sof_ipc_comp_host {
    struct sof_ipc_comp comp;
    struct sof_ipc_comp_config config;
    uint32_t direction;
    uint32_t no_irq;
    uint32_t dmac_config;
} SOF_PACKED;

struct sof_ipc_comp_dai {
    struct sof_ipc_comp comp;
    struct sof_ipc_comp_config config;
    uint32_t direction;
    uint32_t dai_index;
    uint32_t type;
    uint32_t reserved;
} SOF_PACKED;

struct sof_ipc_pipe_new {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t comp_id;
    uint32_t pipeline_id;
    uint32_t sched_id;
    uint32_t core;
    uint32_t period;
    uint32_t priority;
    uint32_t period_mips;
    uint32_t frames_per_sched;
    uint32_t xrun_limit_usecs;
    uint32_t time_domain;
} SOF_PACKED;

struct sof_ipc_pipe_ready {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t comp_id;
} SOF_PACKED;

struct sof_ipc_pipe_comp_connect {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t source_id;
    uint32_t sink_id;
} SOF_PACKED;

struct sof_ipc_pm_ctx_restore {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t reserved;
} SOF_PACKED;

// ---------------------------------------------------------------------------
// DAI_CONFIG payloads
// ---------------------------------------------------------------------------
struct sof_ipc_dai_ssp_params {
    struct sof_ipc_hdr hdr;
    uint16_t reserved1;
    uint16_t mclk_id;
    uint32_t mclk_rate;
    uint32_t fsync_rate;
    uint32_t bclk_rate;
    uint32_t tdm_slots;
    uint32_t rx_slots;
    uint32_t tx_slots;
    uint32_t sample_valid_bits;
    uint16_t tdm_slot_width;
    uint16_t reserved2;
    uint32_t mclk_direction;
    uint16_t frame_pulse_width;
    uint16_t tdm_per_slot_padding_flag;
    uint32_t clks_control;
    uint32_t quirks;
    uint32_t bclk_delay;
} SOF_PACKED;

struct sof_ipc_dai_dmic_pdm_ctrl {
    struct sof_ipc_hdr hdr;
    uint16_t id;
    uint16_t enable_mic_a;
    uint16_t enable_mic_b;
    uint16_t polarity_mic_a;
    uint16_t polarity_mic_b;
    uint16_t clk_edge;
    uint16_t skew;
    uint16_t reserved[3];
} SOF_PACKED;

#define SOF_DAI_INTEL_DMIC_NUM_CTRL 4

struct sof_ipc_dai_dmic_params {
    struct sof_ipc_hdr hdr;
    uint32_t driver_ipc_version;
    uint32_t pdmclk_min;
    uint32_t pdmclk_max;
    uint32_t fifo_fs;
    uint32_t reserved_1;
    uint16_t fifo_bits;
    uint16_t fifo_bits_b;
    uint16_t duty_min;
    uint16_t duty_max;
    uint32_t num_pdm_active;
    uint32_t wake_up_time;
    uint32_t min_clock_on_time;
    uint32_t unmute_ramp_time;
    uint32_t reserved[5];
    struct sof_ipc_dai_dmic_pdm_ctrl pdm[SOF_DAI_INTEL_DMIC_NUM_CTRL];
} SOF_PACKED;

struct sof_ipc_dai_config {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t type;
    uint32_t dai_index;
    uint16_t format;
    uint8_t group_id;
    uint8_t flags;
    uint32_t reserved[8];
    union {
        struct sof_ipc_dai_ssp_params ssp;
        struct sof_ipc_dai_dmic_params dmic;
    } u;
} SOF_PACKED;

// ---------------------------------------------------------------------------
// PCM params (STREAM_PCM_PARAMS, 0x60010000)
// ---------------------------------------------------------------------------
struct sof_ipc_host_buffer {
    struct sof_ipc_hdr hdr;
    uint32_t phy_addr;
    uint32_t pages;
    uint32_t size;
    uint32_t reserved[3];
} SOF_PACKED;

#define SOF_IPC_MAX_CHANNELS 8
#define SOF_IPC_BUFFER_INTERLEAVED 0

struct sof_ipc_stream_params {
    struct sof_ipc_hdr hdr;
    struct sof_ipc_host_buffer buffer;
    uint32_t direction;
    uint32_t frame_fmt;
    uint32_t buffer_fmt;
    uint32_t rate;
    uint16_t stream_tag;
    uint16_t channels;
    uint16_t sample_valid_bytes;
    uint16_t sample_container_bytes;
    uint32_t host_period_bytes;
    uint16_t no_stream_position;
    uint8_t  cont_update_posn;
    uint8_t  reserved0;
    int16_t  ext_data_length;
    uint8_t  reserved[2];
    uint16_t chmap[SOF_IPC_MAX_CHANNELS];
} SOF_PACKED;

struct sof_ipc_pcm_params {
    struct sof_ipc_cmd_hdr hdr;
    uint32_t comp_id;
    uint32_t flags;
    uint32_t reserved[2];
    struct sof_ipc_stream_params params;
} SOF_PACKED;

// ---------------------------------------------------------------------------
// compile-time layout checks (the build fails if a struct drifts)
// ---------------------------------------------------------------------------
static_assert(sizeof(struct sof_ipc_hdr) == 4, "sof_ipc_hdr");
static_assert(sizeof(struct sof_ipc_cmd_hdr) == 8, "sof_ipc_cmd_hdr");
static_assert(sizeof(struct sof_ipc_comp) == 28, "sof_ipc_comp");
static_assert(sizeof(struct sof_ipc_comp_config) == 36, "sof_ipc_comp_config");
static_assert(sizeof(struct sof_ipc_buffer) == 44, "sof_ipc_buffer");
static_assert(sizeof(struct sof_ipc_comp_host) == 76, "sof_ipc_comp_host");
static_assert(sizeof(struct sof_ipc_comp_dai) == 80, "sof_ipc_comp_dai");
static_assert(sizeof(struct sof_ipc_pipe_new) == 48, "sof_ipc_pipe_new");
static_assert(sizeof(struct sof_ipc_pipe_ready) == 12, "sof_ipc_pipe_ready");
static_assert(sizeof(struct sof_ipc_pipe_comp_connect) == 16, "sof_ipc_pipe_comp_connect");
static_assert(sizeof(struct sof_ipc_dai_ssp_params) == 60, "sof_ipc_dai_ssp_params");
static_assert(sizeof(struct sof_ipc_dai_dmic_pdm_ctrl) == 24, "pdm_ctrl");
static_assert(sizeof(struct sof_ipc_dai_dmic_params) == 164, "sof_ipc_dai_dmic_params");
static_assert(sizeof(struct sof_ipc_dai_config) == 216, "sof_ipc_dai_config");
static_assert(sizeof(struct sof_ipc_host_buffer) == 28, "sof_ipc_host_buffer");
static_assert(sizeof(struct sof_ipc_stream_params) == 84, "sof_ipc_stream_params");
static_assert(sizeof(struct sof_ipc_pcm_params) == 108, "sof_ipc_pcm_params");
static_assert(offsetof(struct sof_ipc_dai_config, u) == 52, "dai_config union offset");

// ---------------------------------------------------------------------------
// message builders (shared by the kext and the host-side unit test)
// ---------------------------------------------------------------------------
static inline void sof_pipe_new_init(struct sof_ipc_pipe_new *m,
        uint32_t comp_id, uint32_t pipeline_id, uint32_t sched_id)
{
    *m = (struct sof_ipc_pipe_new){};
    m->hdr.size = (uint32_t)sizeof(*m);
    m->hdr.cmd  = SOF_IPC_CMD_TPLG_PIPE_NEW;
    m->comp_id = comp_id;
    m->pipeline_id = pipeline_id;
    m->sched_id = sched_id;
    m->core = 0;
    m->period = 1000;          // 1 ms, same as the ADL topology
    m->priority = 0;
    m->period_mips = 5000;
    m->frames_per_sched = 0;
    m->xrun_limit_usecs = 0;
    m->time_domain = SOF_TIME_DOMAIN_TIMER;
}

static inline void sof_buffer_new_init(struct sof_ipc_buffer *m,
        uint32_t id, uint32_t pipeline_id, uint32_t size)
{
    *m = (struct sof_ipc_buffer){};
    m->comp.hdr.size = (uint32_t)sizeof(*m);
    m->comp.hdr.cmd  = SOF_IPC_CMD_TPLG_BUFFER_NEW;
    m->comp.id = id;
    m->comp.type = SOF_COMP_BUFFER;
    m->comp.pipeline_id = pipeline_id;
    m->size = size;
    m->caps = SOF_BUF_CAPS_DEFAULT;
}

static inline void sof_comp_host_init(struct sof_ipc_comp_host *m,
        uint32_t id, uint32_t pipeline_id, uint32_t direction, uint32_t frame_fmt)
{
    *m = (struct sof_ipc_comp_host){};
    m->comp.hdr.size = (uint32_t)sizeof(*m);
    m->comp.hdr.cmd  = SOF_IPC_CMD_TPLG_COMP_NEW;
    m->comp.id = id;
    m->comp.type = SOF_COMP_HOST;
    m->comp.pipeline_id = pipeline_id;
    m->config.hdr.size = (uint32_t)sizeof(m->config);
    /* mirror the ADL topology: PCMxP -> sink 2 / source 0, capture -> 0 / 2 */
    m->config.periods_sink   = (direction == SOF_IPC_STREAM_PLAYBACK) ? 2 : 0;
    m->config.periods_source = (direction == SOF_IPC_STREAM_CAPTURE) ? 2 : 0;
    m->config.frame_fmt = frame_fmt;
    m->direction = direction;
}

static inline void sof_comp_dai_init(struct sof_ipc_comp_dai *m,
        uint32_t id, uint32_t pipeline_id, uint32_t direction,
        uint32_t dai_type, uint32_t dai_index, uint32_t frame_fmt)
{
    *m = (struct sof_ipc_comp_dai){};
    m->comp.hdr.size = (uint32_t)sizeof(*m);
    m->comp.hdr.cmd  = SOF_IPC_CMD_TPLG_COMP_NEW;
    m->comp.id = id;
    m->comp.type = SOF_COMP_DAI;
    m->comp.pipeline_id = pipeline_id;
    m->config.hdr.size = (uint32_t)sizeof(m->config);
    m->config.periods_sink   = (direction == SOF_IPC_STREAM_CAPTURE) ? 2 : 0;
    m->config.periods_source = (direction == SOF_IPC_STREAM_PLAYBACK) ? 2 : 0;
    m->config.frame_fmt = frame_fmt;
    m->direction = direction;
    m->dai_index = dai_index;
    m->type = dai_type;
}

static inline void sof_comp_connect_init(struct sof_ipc_pipe_comp_connect *m,
        uint32_t source_id, uint32_t sink_id)
{
    *m = (struct sof_ipc_pipe_comp_connect){};
    m->hdr.size = (uint32_t)sizeof(*m);
    m->hdr.cmd  = SOF_IPC_CMD_TPLG_COMP_CONNECT;
    m->source_id = source_id;
    m->sink_id = sink_id;
}

static inline void sof_pipe_ready_init(struct sof_ipc_pipe_ready *m, uint32_t comp_id)
{
    *m = (struct sof_ipc_pipe_ready){};
    m->hdr.size = (uint32_t)sizeof(*m);
    m->hdr.cmd  = SOF_IPC_CMD_TPLG_PIPE_COMPLETE;
    m->comp_id = comp_id;
}

static inline void sof_pm_ctx_restore_init(struct sof_ipc_pm_ctx_restore *m)
{
    *m = (struct sof_ipc_pm_ctx_restore){};
    m->hdr.size = (uint32_t)sizeof(*m);
    m->hdr.cmd  = SOF_IPC_CMD_PM_CTX_RESTORE;
}

static inline void sof_dai_config_ssp_init(struct sof_ipc_dai_config *c,
        uint32_t dai_index, uint16_t format)
{
    *c = (struct sof_ipc_dai_config){};
    c->hdr.size = (uint32_t)sizeof(*c);
    c->hdr.cmd  = SOF_IPC_CMD_DAI_CONFIG;
    c->type = SOF_DAI_INTEL_SSP;
    c->dai_index = dai_index;
    c->format = format;
    c->group_id = 0;
    c->flags = SOF_DAI_CONFIG_FLAGS_HW_PARAMS;
}

static inline void sof_dai_config_dmic_init(struct sof_ipc_dai_config *c)
{
    *c = (struct sof_ipc_dai_config){};
    c->hdr.size = (uint32_t)sizeof(*c);
    c->hdr.cmd  = SOF_IPC_CMD_DAI_CONFIG;
    c->type = SOF_DAI_INTEL_DMIC;
    c->dai_index = 0;
    c->format = SOF_DAI_FMT_PDM;
    c->group_id = 0;
    c->flags = SOF_DAI_CONFIG_FLAGS_HW_PARAMS;
}

// STREAM_PCM_PARAMS: 108-byte message, params.hdr.size = 84
static inline void sof_pcm_params_init(struct sof_ipc_pcm_params *m,
        uint32_t comp_id, uint32_t direction, uint32_t frame_fmt,
        uint16_t stream_tag, uint16_t channels, uint16_t sample_bytes,
        uint32_t phy_addr, uint32_t pages, uint32_t buffer_size,
        uint32_t host_period_bytes)
{
    *m = (struct sof_ipc_pcm_params){};
    m->hdr.size = (uint32_t)sizeof(*m);
    m->hdr.cmd  = SOF_IPC_CMD_STREAM_PCM_PARAMS;
    m->comp_id  = comp_id;
    m->params.hdr.size = (uint32_t)sizeof(m->params);
    m->params.buffer.phy_addr = phy_addr;
    m->params.buffer.pages = pages;
    m->params.buffer.size = buffer_size;
    m->params.direction = direction;
    m->params.frame_fmt = frame_fmt;
    m->params.buffer_fmt = SOF_IPC_BUFFER_INTERLEAVED;
    m->params.rate = 48000;
    m->params.stream_tag = stream_tag;
    m->params.channels = channels;
    m->params.sample_valid_bytes = sample_bytes;
    m->params.sample_container_bytes = sample_bytes;
    m->params.host_period_bytes = host_period_bytes;
    m->params.no_stream_position = 1;
}

#endif // RedrixSofIpc_hpp
