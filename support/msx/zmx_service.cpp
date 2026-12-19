//============================================================================
//  ZMX Service for Main_MiSTer
//  Polls MSX FPGA core via EXT_BUS SPI and bridges transactions to zmxdrive
//============================================================================

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <dlfcn.h>
#include <sys/stat.h>

#include "zmx_service.h"
#include "../../user_io.h"
#include "../../fpga_io.h"

// ZMXDrive plugin C API types
typedef int (*RomTransferCallback)(const unsigned char *data, unsigned int size, int mapper_type, int slot);
typedef int (*Mv2FrameCallback)(const unsigned char *vram_12k, int page, const short *pcm_stereo, int pcm_samples);
typedef void (*Mv2StopCallback)(void);
typedef void (*Mv2SwapCallback)(int bank);
typedef int (*Mv2AudioLevelCallback)(void);
typedef void (*zmx_init_fn)(char *path);
typedef unsigned char (*zmx_msxread_fn)(int cmd, unsigned short addr);
typedef void (*zmx_msxwrite_fn)(int cmd, unsigned short addr, unsigned char value);
typedef void (*zmx_reset_fn)(void);
typedef void (*zmx_idle_fn)(void);
typedef int (*zmx_mount_rom_fn)(const char *filepath);
typedef void (*zmx_umount_rom_fn)(void);
typedef void (*zmx_set_rom_transfer_callback_fn)(RomTransferCallback cb);
typedef void (*zmx_set_mv2_callbacks_fn)(Mv2FrameCallback frame_cb, Mv2StopCallback stop_cb);
typedef void (*zmx_set_mv2_swap_callback_fn)(Mv2SwapCallback swap_cb);
typedef void (*zmx_set_mv2_audio_level_callback_fn)(Mv2AudioLevelCallback level_cb);

static void *zmx_dl_handle = NULL;
static int zmx_plugin_missing = 0;
static zmx_init_fn p_zmx_init = NULL;
static zmx_msxread_fn p_zmx_msxread = NULL;
static zmx_msxwrite_fn p_zmx_msxwrite = NULL;
static zmx_reset_fn p_zmx_reset = NULL;
static zmx_idle_fn p_zmx_idle = NULL;
static zmx_mount_rom_fn p_zmx_mount_rom = NULL;
static zmx_umount_rom_fn p_zmx_umount_rom = NULL;
static zmx_set_rom_transfer_callback_fn p_zmx_set_rom_transfer_callback = NULL;
static zmx_set_mv2_callbacks_fn p_zmx_set_mv2_callbacks = NULL;
static zmx_set_mv2_swap_callback_fn p_zmx_set_mv2_swap_callback = NULL;
static zmx_set_mv2_audio_level_callback_fn p_zmx_set_mv2_audio_level_callback = NULL;

// SPI command IDs matching rtl/peripheral/zmx_bridge.sv
#define CMD_ZMX_POLL        0x68
#define CMD_ZMX_ADDR        0x69
#define CMD_ZMX_RESP        0x6A
#define CMD_ZMX_MV2_STATUS  0x6B
#define CMD_ZMX_ROM_START   0x78
#define CMD_ZMX_ROM_DATA    0x79
#define CMD_ZMX_ROM_END     0x7A
#define CMD_ZMX_ROM_UNMOUNT 0x7B
#define CMD_ZMX_MV2_FRAME   0x7C
#define CMD_ZMX_MV2_AUDIO   0x7D
#define CMD_ZMX_MV2_STOP    0x7E
#define CMD_ZMX_MV2_SWAP    0x7F

static int zmx_active = 0;
static int zmx_poll_session_open = 0;
static char last_mapper_info[128] = "None";

static const char *zmx_mapper_name(int id)
{
	switch (id & 0x07) {
		case 0: return "KONAMI_SCC";
		case 1: return "ASCII8";
		case 2: return "KONAMI4";
		case 3: return "ASCII16";
		case 4: return "PLAIN";
		case 5: return "GENERIC8";
		default: return "UNKNOWN";
	}
}

static int zmx_service_rom_transfer_cb(const unsigned char *data, unsigned int size, int mapper_type, int slot)
{
	if (!data || size == 0) return -1;

	// If invoked from inside msxwrite/msxread during a CMD_ZMX_POLL SPI session,
	// finish and close the open poll session first so byte_cnt resets to 0 on FPGA.
	if (zmx_poll_session_open) {
		fpga_spi_write16_fast(0);
		fpga_spi_barrier();
		DisableIO();
		zmx_poll_session_open = 0;
	}

	printf("[ZMX] Transferring ROM to MSX_MiSTer hardware mapper (size=%u, mapper=%d (%s), slot=0x%02X, mode=%s)...\n",
	       size, mapper_type, zmx_mapper_name(mapper_type), slot & 0xFF, (slot & 0x40) ? "direct_jump" : "cold_reset");
	snprintf(last_mapper_info, sizeof(last_mapper_info), "%s (ID %d, %uKB, slot=0x%02X, %s)",
	         zmx_mapper_name(mapper_type), mapper_type, size / 1024, slot & 0xFF,
	         (slot & 0x40) ? "direct_jump" : "cold_reset");

	EnableIO();
	spi_uio_cmd_cont(CMD_ZMX_ROM_START);
	spi_w(((mapper_type & 0x07) << 8) | (slot & 0xFF));
	DisableIO();

	EnableIO();
	spi_uio_cmd_cont(CMD_ZMX_ROM_DATA);
	uint16_t max_fifo = 0;
	for (unsigned int i = 0; i < size; i += 2) {
		uint16_t word = data[i];
		if (i + 1 < size) {
			word |= ((uint16_t)data[i + 1]) << 8;
		} else {
			word |= 0xFF00;
		}
		uint16_t st = spi_w(word);
		if ((st & 0xC000) == 0x8000) {
			uint16_t fcnt = st & 0x3FFF;
			if (fcnt > max_fifo) max_fifo = fcnt;
			if (fcnt > 4096) usleep(500);
		}
	}
	DisableIO();

	EnableIO();
	spi_uio_cmd_cont(CMD_ZMX_ROM_END);
	spi_w(0);
	DisableIO();

	printf("[ZMX] Hardware ROM transfer complete (%u bytes, max_fifo=%u).\n", size, max_fifo);
	return 0;
}

static int zmx_service_mv2_frame_cb(const unsigned char *vram_12k, int page, const short *pcm_stereo, int pcm_samples)
{
	if (!vram_12k && (!pcm_stereo || pcm_samples <= 0)) return -1;

	if (zmx_poll_session_open) {
		fpga_spi_write16_fast(0);
		fpga_spi_barrier();
		DisableIO();
		zmx_poll_session_open = 0;
	}

	// Stream 12,320 bytes (6160 words: 12KB VRAM + 30-byte palette) into FPGA 16KB M10K BRAM
	// Use fpga_spi_write16_fast with ~50ns pacing (>2 clk_sys cycles) for zero drift and ~3ms transfer.
	if (vram_12k) {
		EnableIO();
		spi_uio_cmd_cont(CMD_ZMX_MV2_FRAME);
		spi_w((uint16_t)(page & 1));
		const uint16_t *vp = (const uint16_t *)vram_12k;
		for (int i = 0; i < 6160; i++) {
			fpga_spi_write16_fast(vp[i]);
			for (volatile int d = 0; d < 6; d++) asm volatile("");
		}
		fpga_spi_barrier();
		DisableIO();
	}

	if (pcm_stereo && pcm_samples > 0) {
		EnableIO();
		spi_uio_cmd_cont(CMD_ZMX_MV2_AUDIO);
		int nwords = pcm_samples * 2;
		const uint16_t *p = (const uint16_t *)pcm_stereo;
		for (int i = 0; i < nwords; i++) {
			fpga_spi_write16_fast(p[i]);
			for (volatile int d = 0; d < 8; d++) asm volatile("");
		}
		fpga_spi_barrier();
		DisableIO();
	}

	return 0;
}

static void zmx_service_mv2_stop_cb(void)
{
	if (zmx_poll_session_open) {
		fpga_spi_write16_fast(0);
		fpga_spi_barrier();
		DisableIO();
		zmx_poll_session_open = 0;
	}
	EnableIO();
	spi_uio_cmd_cont(CMD_ZMX_MV2_STOP);
	DisableIO();
}

static void zmx_service_mv2_swap_cb(int bank)
{
	if (zmx_poll_session_open) {
		fpga_spi_write16_fast(0);
		fpga_spi_barrier();
		DisableIO();
		zmx_poll_session_open = 0;
	}
	EnableIO();
	spi_uio_cmd_cont(CMD_ZMX_MV2_SWAP);
	spi_w((uint16_t)(bank & 1));
	DisableIO();
}

static int zmx_service_mv2_audio_level_cb(void)
{
	if (zmx_poll_session_open) {
		fpga_spi_write16_fast(0);
		fpga_spi_barrier();
		DisableIO();
		zmx_poll_session_open = 0;
	}
	EnableIO();
	fpga_spi_write16_fast(CMD_ZMX_MV2_STATUS);
	uint16_t words = fpga_spi_read16_fast();
	DisableIO();
	return (int)((words & 0x7FFF) >> 1);
}

static int zmx_load_plugin()
{
	if (zmx_dl_handle) return 1;
	if (zmx_plugin_missing) return 0;

	static const char *search_paths[] = {
		"/media/fat/zmxdrive.zxm",
		"/media/fat/msx/zmxdrive.zxm",
		"/media/fat/games/MSX/zmxdrive.zxm",
		"./zmxdrive.zxm",
		NULL
	};

	for (int i = 0; search_paths[i]; i++) {
		if (access(search_paths[i], F_OK) != 0) continue;
		void *h = dlopen(search_paths[i], RTLD_NOW | RTLD_LOCAL);
		if (!h) {
			printf("[ZMX] dlopen(%s) failed: %s\n", search_paths[i], dlerror());
			continue;
		}

		p_zmx_init       = (zmx_init_fn)dlsym(h, "init");
		p_zmx_msxread    = (zmx_msxread_fn)dlsym(h, "msxread");
		p_zmx_msxwrite   = (zmx_msxwrite_fn)dlsym(h, "msxwrite");
		p_zmx_reset      = (zmx_reset_fn)dlsym(h, "reset");
		p_zmx_idle       = (zmx_idle_fn)dlsym(h, "zmx_plugin_idle");
		p_zmx_mount_rom  = (zmx_mount_rom_fn)dlsym(h, "zmx_mount_rom");
		p_zmx_umount_rom = (zmx_umount_rom_fn)dlsym(h, "zmx_umount_rom");
		p_zmx_set_rom_transfer_callback = (zmx_set_rom_transfer_callback_fn)dlsym(h, "zmx_set_rom_transfer_callback");
		p_zmx_set_mv2_callbacks = (zmx_set_mv2_callbacks_fn)dlsym(h, "zmx_set_mv2_callbacks");
		p_zmx_set_mv2_swap_callback = (zmx_set_mv2_swap_callback_fn)dlsym(h, "zmx_set_mv2_swap_callback");
		p_zmx_set_mv2_audio_level_callback = (zmx_set_mv2_audio_level_callback_fn)dlsym(h, "zmx_set_mv2_audio_level_callback");

		if (!p_zmx_init || !p_zmx_msxread || !p_zmx_msxwrite || !p_zmx_reset) {
			printf("[ZMX] Missing required symbols in %s\n", search_paths[i]);
			dlclose(h);
			p_zmx_init = NULL;
			p_zmx_msxread = NULL;
			p_zmx_msxwrite = NULL;
			p_zmx_reset = NULL;
			p_zmx_mount_rom = NULL;
			p_zmx_umount_rom = NULL;
			p_zmx_set_rom_transfer_callback = NULL;
			continue;
		}

		zmx_dl_handle = h;
		printf("[ZMX] Loaded plugin: %s\n", search_paths[i]);
		return 1;
	}

	printf("[ZMX] zmxdrive.zxm plugin not found in /media/fat/ or /media/fat/msx/\n");
	zmx_plugin_missing = 1;
	return 0;
}

static int zmx_dir_exists(const char *path)
{
	struct stat st;
	return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
}

static void zmx_resolve_rom_path(const char *fallback_path, char *out, size_t out_size)
{
	static const char *subdirs[] = { "games/MSX", "MSX", "roms", NULL };
	char candidate[512];

	// 1. Prioritize USB storage (/media/usb0 .. /media/usb5)
	for (int u = 0; u < 6; u++) {
		for (int d = 0; subdirs[d]; d++) {
			snprintf(candidate, sizeof(candidate), "/media/usb%d/%s", u, subdirs[d]);
			if (zmx_dir_exists(candidate)) {
				snprintf(out, out_size, "%s", candidate);
				return;
			}
		}
	}

	// 2. Fallback to SD card (/media/fat/...)
	for (int d = 0; subdirs[d]; d++) {
		snprintf(candidate, sizeof(candidate), "/media/fat/%s", subdirs[d]);
		if (zmx_dir_exists(candidate)) {
			snprintf(out, out_size, "%s", candidate);
			return;
		}
	}

	if (fallback_path && strlen(fallback_path)) {
		snprintf(out, out_size, "%s", fallback_path);
	} else {
		snprintf(out, out_size, ".");
	}
}

void zmx_service_init(const char *rom_path)
{
	if (!zmx_load_plugin()) {
		zmx_active = 0;
		return;
	}

	char path[512] = ".";
	zmx_resolve_rom_path(rom_path, path, sizeof(path));

	if (p_zmx_set_rom_transfer_callback) {
		p_zmx_set_rom_transfer_callback(zmx_service_rom_transfer_cb);
	}
	if (p_zmx_set_mv2_callbacks) {
		p_zmx_set_mv2_callbacks(zmx_service_mv2_frame_cb, zmx_service_mv2_stop_cb);
	}
	if (p_zmx_set_mv2_swap_callback) {
		p_zmx_set_mv2_swap_callback(zmx_service_mv2_swap_cb);
	}
	if (p_zmx_set_mv2_audio_level_callback) {
		p_zmx_set_mv2_audio_level_callback(zmx_service_mv2_audio_level_cb);
	}
	p_zmx_init(path);
	zmx_active = 1;
	printf("[ZMX] Service initialized with path: %s\n", path);
}

static unsigned long total_polls = 0;
static unsigned long total_tx = 0;
static unsigned long total_slot_tx = 0;
static uint16_t last_status = 0;
static unsigned long total_io_tx = 0;
static unsigned long total_mem_rd = 0;
static unsigned long total_mem_wr = 0;
static uint8_t last_cmd = 0;
static uint16_t last_addr = 0;
static uint8_t last_wdata = 0;
static uint8_t last_rdata = 0;
static uint8_t last_slot_cmd = 0;
static uint16_t last_slot_addr = 0;
static uint8_t last_slot_wdata = 0;
static uint8_t last_slot_rdata = 0;
static time_t last_report_time = 0;

struct TxHistory {
	uint8_t cmd;
	uint16_t addr;
	uint8_t wdata;
	uint8_t rdata;
};
static TxHistory history[8] = {};
static int hist_idx = 0;
static char last_mounted_rom[256] = "None";

static void zmx_update_diagnostic_file(int enabled)
{
	time_t now = time(NULL);
	if (now == last_report_time) return;
	last_report_time = now;

	FILE *fp = fopen("/tmp/zmx_status.log", "w");
	if (fp) {
		uint8_t magic = (last_status >> 8) & 0xFF;
		fprintf(fp, "=== ZMX Bridge Diagnostic Status ===\n");
		fprintf(fp, "Bridge Enabled (OSD [19:18]): %d\n", enabled);
		fprintf(fp, "ZMX Service Active:          %d\n", zmx_active);
		fprintf(fp, "Mounted Slot 1 ROM:          %s\n", last_mounted_rom);
		fprintf(fp, "Active Hardware Mapper:      %s\n", last_mapper_info);
		fprintf(fp, "FPGA SPI Link:               %s (status=0x%04X, magic=0x%02X)\n",
			(magic == 0xA5) ? "OK (Magic 0xA5 confirmed)" : "WAITING / NO_REPLY (got 0x0000)",
			last_status, magic);
		fprintf(fp, "Total SPI Polls:             %lu\n", total_polls);
		fprintf(fp, "Total MSX Bus Transactions:  %lu (IO=%lu, MemRD=%lu, MemWR=%lu)\n",
			total_tx, total_io_tx, total_mem_rd, total_mem_wr);
		fprintf(fp, "Slot Memory Transactions:    %lu\n", total_slot_tx);
		fprintf(fp, "Last Any Access:             cmd=0x%02X, addr=0x%04X, wdata=0x%02X -> rdata=0x%02X\n",
			last_cmd, last_addr, last_wdata, last_rdata);
		fprintf(fp, "Last Slot Access:            cmd=0x%02X, addr=0x%04X, wdata=0x%02X -> rdata=0x%02X\n",
			last_slot_cmd, last_slot_addr, last_slot_wdata, last_slot_rdata);
		fprintf(fp, "Recent Transactions History:\n");
		for (int i = 0; i < 8; i++) {
			int idx = (hist_idx + i) % 8;
			if (history[idx].cmd != 0 || history[idx].addr != 0) {
				fprintf(fp, "  [%d] cmd=0x%02X, addr=0x%04X, wdata=0x%02X -> rdata=0x%02X\n",
					i, history[idx].cmd, history[idx].addr, history[idx].wdata, history[idx].rdata);
			}
		}
		fprintf(fp, "Timestamp:                   %s\n", ctime(&now));
		fclose(fp);
	}
}

static uint32_t zmx_enabled = 0;

void zmx_service_poll()
{
	static uint32_t poll_tick = 0;

	// Check status periodically every ~512 polls (~20-50ms) to avoid overhead
	if ((++poll_tick & 0x1FF) == 0) {
		uint32_t bridge_opt = user_io_status_get("[19:18]");
		zmx_enabled = (bridge_opt < 2) ? 1 : 0;
		zmx_update_diagnostic_file(zmx_enabled);
	}

	if (!zmx_enabled) {
		if (zmx_active) zmx_service_stop();
		return;
	}

	if (!zmx_active) {
		zmx_service_init("/media/fat/games/MSX");
		if (!zmx_active) return;
	}

	// High-performance adaptive spin-burst loop with direct fast SPI:
	// Eliminates redundant AXI read bus stalls on writes, and reads status + addr
	// and writes rdata back with minimum round-trip latency.
	int tx_count = 0;
	int idle_count = 0;

	while (tx_count < 40960 && idle_count < (tx_count > 0 ? 32 : 4)) {
		total_polls++;

		// 1. Single SPI session start: Poll FPGA for pending transaction
		EnableIO();
		fpga_spi_write16_fast(CMD_ZMX_POLL);
		uint16_t status = fpga_spi_read16_fast();

		last_status = status;
		uint8_t core_reset = (status >> 7) & 0x01;
		if (core_reset) {
			printf("[ZMX] Core RESET detected from FPGA, resetting zmxdrive\n");
			if (p_zmx_reset) p_zmx_reset();
		}

		uint8_t pending = status & 0x01;
		if (!pending) {
			DisableIO();
			idle_count++;
			continue;
		}

		// Reset idle count when a valid transaction is detected
		idle_count = 0;
		tx_count++;

		uint8_t cmd = (status >> 1) & 0x3F;

		// 2. Read 16-bit address in the SAME SPI session
		uint16_t addr = fpga_spi_read16_fast();

		uint8_t wdata = 0;
		uint8_t rdata = 0xFF;

		if (cmd == 0x01 || cmd == 0x11 || cmd == 0x03) {
			// Memory Write (WR_SLTSL1, WR_SLTSL2) or IO Write (WR_IO)
			// Read write data from FPGA
			uint16_t wdata_word = fpga_spi_read16_fast();
			wdata = wdata_word & 0xFF;
			zmx_poll_session_open = 1;
			p_zmx_msxwrite(cmd, addr, wdata);

			if (zmx_poll_session_open) {
				// Acknowledge completion and clear pending -> releases CPU WAIT!
				fpga_spi_write16_fast(0);
				// Hardware barrier: flush write and ensure FPGA latches strobe before disabling IO
				fpga_spi_barrier();
				DisableIO();
				zmx_poll_session_open = 0;
			}
		} else {
			// Memory Read (RD_SLTSL1, RD_SLTSL2) or IO Read (RD_IO)
			zmx_poll_session_open = 1;
			rdata = p_zmx_msxread(cmd, addr);

			if (zmx_poll_session_open) {
				// Send rdata back to FPGA immediately -> latches data & releases CPU WAIT!
				fpga_spi_write16_fast(rdata);
				// Hardware barrier: flush write and ensure FPGA latches slt_rdata before disabling IO
				fpga_spi_barrier();
				DisableIO();
				zmx_poll_session_open = 0;
			}
		}

		total_tx++;
		if (cmd == 0x02 || cmd == 0x03) total_io_tx++;
		else if (cmd == 0x00 || cmd == 0x10) total_mem_rd++;
		else if (cmd == 0x01 || cmd == 0x11) total_mem_wr++;

		last_cmd = cmd;
		last_addr = addr;
		last_wdata = wdata;
		last_rdata = rdata;

		history[hist_idx].cmd = cmd;
		history[hist_idx].addr = addr;
		history[hist_idx].wdata = wdata;
		history[hist_idx].rdata = rdata;
		hist_idx = (hist_idx + 1) % 8;

		// Any slot memory transaction (RD_SLTSL1, RD_SLTSL2, WR_SLTSL1, WR_SLTSL2)
		if (cmd == 0x00 || cmd == 0x10 || cmd == 0x01 || cmd == 0x11) {
			total_slot_tx++;
			last_slot_cmd = cmd;
			last_slot_addr = addr;
			last_slot_wdata = wdata;
			last_slot_rdata = rdata;
		}
	}

	// Run background/idle prefetch (e.g. MV2 next frame read+decode+SPI into inactive FPGA bank)
	if (p_zmx_idle) {
		p_zmx_idle();
	}
}

void zmx_service_reset()
{
	printf("[ZMX] Reset requested: resetting zmxdrive mapper & slot state\n");
	snprintf(last_mapper_info, sizeof(last_mapper_info), "None");
	if (p_zmx_reset) p_zmx_reset();
}

void zmx_service_stop()
{
	if (zmx_active) {
		zmx_active = 0;
		if (p_zmx_reset) p_zmx_reset();
		printf("[ZMX] Service stopped\n");
	}
}

int zmx_service_mount(const char *filepath)
{
	if (!filepath || !strlen(filepath)) return 0;

	// Allow retrying plugin load when explicitly requested via mount
	zmx_plugin_missing = 0;

	// Ensure service is initialized
	if (!zmx_active) {
		char dir[512] = "/media/fat/games/MSX";
		zmx_service_init(dir);
		if (!zmx_active) return 0;
	}

	// Reset mapper and slot state before loading new ROM to prevent stale mapper state
	if (p_zmx_reset) p_zmx_reset();

	// Auto-enable ZMX Bridge to Slot 1 if disabled
	uint32_t bridge_opt = user_io_status_get("[19:18]");
	if (bridge_opt >= 2) {
		user_io_status_set("[19:18]", 0);
		zmx_enabled = 1;
		printf("[ZMX] Auto-enabled ZMX Bridge to Slot 1\n");
	} else {
		zmx_enabled = 1;
	}

	// Reset slot transaction log for clean boot capture
	unlink("/tmp/zmx_slot_boot.log");
	total_slot_tx = 0;

	int ret = p_zmx_mount_rom ? p_zmx_mount_rom(filepath) : 0;
	if (ret) {
		snprintf(last_mounted_rom, sizeof(last_mounted_rom), "%s (Mounted OK)", filepath);
		printf("[ZMX] Successfully mounted ROM to Slot 1: %s\n", filepath);
	} else {
		snprintf(last_mounted_rom, sizeof(last_mounted_rom), "%s (Load Failed)", filepath);
		printf("[ZMX] Failed to mount ROM: %s\n", filepath);
	}
	return ret;
}

void zmx_service_umount()
{
	EnableIO();
	spi_uio_cmd_cont(CMD_ZMX_ROM_UNMOUNT);
	spi_w(0);
	DisableIO();

	if (p_zmx_umount_rom) p_zmx_umount_rom();
	if (p_zmx_reset) p_zmx_reset();
}

