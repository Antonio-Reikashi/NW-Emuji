// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vice.h"

#include <sys/types.h>

#include "archdep.h"
#include "archdep_current_dir.h"
#include "archdep_default_portable_resource_file_name.h"
#include "archdep_default_resource_file_name.h"
#include "archdep_default_rtc_file_name.h"
#include "archdep_dir.h"
#include "archdep_make_backup_filename.h"
#include "archdep_mkdir.h"
#include "archdep_mkstemp_fd.h"
#include "archdep_path_is_relative.h"
#include "archdep_real_path.h"
#include "archdep_remove.h"
#include "archdep_rename.h"
#include "archdep_rtc_get_centisecond.h"
#include "archdep_startup_log_error.h"
#include "autostart.h"
#include "c64-cmdline-options.h"
#include "c64exp-cmdline-options.h"
#include "c64ui.h"
#include "cbmimage.h"
#include "cmdline.h"
#include "console.h"
#include "cpmcart.h"
#include "drive-cmdline-options.h"
#include "fliplist.h"
#include "fsdevice.h"
#include "fullscreen.h"
#include "gfxoutput.h"
#include "iec-cmdline-options.h"
#include "ieee-cmdline-options.h"
#include "imagecontents.h"
#include "init.h"
#include "initcmdline.h"
#include "lib.h"
#include "log.h"
#include "monitor.h"
#include "monitor_binary.h"
#include "monitor_network.h"
#include "mousedrv.h"
#include "network.h"
#include "printer.h"
#include "profiler.h"
#include "rs232drv.h"
#include "rsuser.h"
#include "sampler.h"
#include "screenshot.h"
#include "serial.h"
#include "sid-cmdline-options.h"
#include "tcbm-cmdline-options.h"
#include "types.h"
#include "uiapi.h"
#include "vice-event.h"
#include "vicii.h"

#include "nwcore.h"

int nw_disk_led;
int nw_tape_motor;
int autostart_ignore_reset;
int autostart_tape_basic_load;
bool video_disabled_mode;
bool maincpu_profiling;
bool console_mode;
unsigned monitor_mask[NUM_MEMSPACES];
monitor_cartridge_commands_t mon_cart_cmd;

void archdep_closedir(archdep_dir_t *dir) {}
char *archdep_current_dir(void) { return lib_strdup("/"); }
char *archdep_default_portable_resource_file_name(void) { return lib_strdup("/none"); }
char *archdep_default_resource_file_name(void) { return lib_strdup("/none"); }
char *archdep_default_rtc_file_name(void) { return lib_strdup("/none"); }
char *archdep_make_backup_filename(const char *fname) { return lib_strdup("/none"); }
int archdep_mkdir(const char *pathname, int mode) { return -1; }
FILE *archdep_mkstemp_fd(char **filename, const char *mode) { return NULL; }
archdep_dir_t * archdep_opendir(const char *path, int mode) { return NULL; }
int archdep_path_is_relative(const char *path) { return 0; }
const char * archdep_readdir(archdep_dir_t *dir) { return NULL; }
int archdep_real_path_equal(const char *path1, const char *path2) { return !strcmp(path1, path2); }
int archdep_remove(const char *path) { return -1; }
int archdep_rename(const char *oldpath, const char *newpath) { return -1; }
int archdep_rtc_get_centisecond(void) { return 0; }
void archdep_shutdown(void) {}
void archdep_startup_log_error(const char *format, ...) {}
void asm6502_init(struct monitor_cpu_type_s *monitor_cpu_type) {}
void asmR65C02_init(struct monitor_cpu_type_s *monitor_cpu_type) {}
void asmz80_init(struct monitor_cpu_type_s *monitor_cpu_type) {}
void autostart_advance(void) {}
int autostart_cmdline_options_init(void) { return 0; }
int autostart_in_progress(void) { return 0; }
int autostart_init(int default_seconds, int handle_drive_true_emulation) { return 0; }
void autostart_reset(void) {}
int autostart_resources_init(void) { return 0; }
void autostart_resources_shutdown(void) {}
void autostart_shutdown(void) {}
int c64_cmdline_options_init(void) { return 0; }
int c64exp_cmdline_options_init(void) { return 0; }
int c64scui_init(void) { return 0; }
int c64scui_init_early(void) { return 0; }
void c64scui_shutdown(void) {}
int cbmimage_create_dhd_image(const char *name, const char *diskname, unsigned int type) { return -1; }
int cbmimage_create_dxm_image(const char *name, const char *diskname, unsigned int type) { return -1; }
int cbmimage_create_image(const char *name, unsigned int type) { return -1; }
int cmdline_option_exists(const char *name) { return 0; }
int cmdline_register_options(const cmdline_option_t *c) { return 0; }
void cmdline_shutdown(void) {}
int console_close_all(void) { return 0; }
void cpmcart_ba_register(cpmcart_ba_check_callback_t *ba_check, cpmcart_ba_steal_callback_t *ba_steal, int *ba_var, int ba_mask) {}
int cpmcart_cart_enabled(void) { return 0; }
void cpmcart_check_and_run_z80(void) {}
int cpmcart_cmdline_options_init(void) { return 0; }
int cpmcart_disable(void) { return 0; }
int cpmcart_enable(void) { return 0; }
void cpmcart_reset(void) {}
int cpmcart_resources_init(void) { return 0; }
int cpmcart_snapshot_read_module(snapshot_t *s) { return 0; }
int cpmcart_snapshot_write_module(snapshot_t *s) { return 0; }
image_contents_t *diskcontents_iec_read(unsigned int unit) { return NULL; }
int drive_cmdline_options_init(void) { return 0; }
int event_cmdline_options_init(void) { return 0; }
void event_init(void) {}
int event_playback_active(void) { return 0; }
void event_record(unsigned int type, void *data, unsigned int size) {}
void event_record_attach_image(unsigned int unit, unsigned int drive, const char *filename, unsigned int read_only) {}
void event_record_in_list(event_list_state_t *list, unsigned int type, void *data, unsigned int size) {}
void event_reset_ack(void) {}
int event_resources_init(void) { return 0; }
void event_shutdown(void) {}
int fliplist_cmdline_options_init(void) { return 0; }
int fliplist_resources_init(void) { return 0; }
void fliplist_resources_shutdown(void) {}
void fliplist_set_current(unsigned int unit, const char *image) {}
void fliplist_shutdown(void) {}
int fsdevice_attach(unsigned int device, unsigned int drive, const char *name) { return -1; }
int fsdevice_cmdline_options_init(void) { return 0; }
void fsdevice_init(void) {}
int fsdevice_resources_init(void) { return 0; }
void fsdevice_resources_shutdown(void) {}
void fsdevice_shutdown(void) {}
void fullscreen_capability(struct cap_fullscreen_s *cap_fullscreen) {}
int gfxoutput_init(void) { return 0; }
void gfxoutput_shutdown(void) {}
int iec_cmdline_options_init(void) { return 0; }
int ieee_cmdline_options_init(void) { return 0; }
void init_cmdline_options_fail(const char *module) {}
int init_main_is_done(void) { return 1; }
void init_resource_fail(const char *module) {}
void initcmdline_check_attach(void) {}
void initcmdline_shutdown(void) {}
int log_close(log_t log) { return 0; }
void log_close_all(void) {}
int log_debug(log_t log, const char *format, ...) { return 0; }
int log_error(log_t log, const char *format, ...) { return 0; }
int log_message(log_t log, const char *format, ...) { return 0; }
log_t log_open(const char *id) { return LOG_DEFAULT; }
int log_printf(const char *format, ...) { return 0; }
void log_resources_shutdown(void) {}
int log_verbose(log_t log, const char *format, ...) { return 0; }
int log_warning(log_t log, const char *format, ...) { return 0; }
void mon_ioreg_add_list(struct mem_ioreg_list_s **list, const char *name, int start, int end, void *dump, void *context, int mirror_mode) {}
int mon_out(const char *format, ...) { return 0; }
ui_jam_action_t monitor_binary_ui_jam_dialog(const char *format, ...) { return 0; }
int monitor_check_breakpoints(MEMSPACE mem, uint16_t addr) { return 0; }
void monitor_check_icount(uint16_t a) {}
void monitor_check_icount_interrupt(void) {}
void monitor_check_watchpoints(unsigned int lastpc, unsigned int pc) {}
int monitor_diskspace_mem(int dnr) { return 0; }
void monitor_init(monitor_interface_t * maincpu_interface, monitor_interface_t * drive_interface_init[], struct monitor_cpu_type_s **asmarray) {}
void monitor_interface_destroy(monitor_interface_t *monitor_interface) { lib_free(monitor_interface); }
monitor_interface_t *monitor_interface_new(void) { return lib_calloc(1, sizeof(monitor_interface_t)); }
int monitor_is_binary(void) { return 0; }
int monitor_is_remote(void) { return 0; }
ui_jam_action_t monitor_network_ui_jam_dialog(const char *format, ...) { return 0; }
void monitor_reset_hook(void) {}
void monitor_resources_shutdown(void) {}
void monitor_shutdown(void) {}
void monitor_startup(MEMSPACE mem) {}
void monitor_watch_push_load_addr(uint16_t addr, MEMSPACE mem) {}
void monitor_watch_push_store_addr(uint16_t addr, MEMSPACE mem) {}
int mousedrv_cmdline_options_init(void) { return 0; }
void mousedrv_init(void) {}
void mousedrv_mouse_changed(void) {}
int mousedrv_resources_init(const mouse_func_t *funcs) { return 0; }
void network_attach_image(unsigned int unit, const char *filename) {}
int network_connected(void) { return 0; }
void network_event_record(unsigned int type, void *data, unsigned int size) {}
int network_get_mode(void) { return NETWORK_IDLE; }
void network_hook(void) {}
void network_shutdown(void) {}
int printer_cmdline_options_init(void) { return 0; }
void printer_init(void) {}
void printer_reset(void) {}
int printer_resources_init(void) { return 0; }
void printer_resources_shutdown(void) {}
void printer_serial_init(void) {}
int printer_serial_init_cmdline_options(void) { return 0; }
int printer_serial_init_resources(void) { return 0; }
int printer_serial_late_init(void) { return 0; }
void printer_serial_shutdown(void) {}
void printer_shutdown(void) {}
int printer_userport_cmdline_options_init(void) { return 0; }
int printer_userport_init_resources(void) { return 0; }
int printer_userport_resources_init(void) { return 0; }
void profile_int(uint16_t pc_dst, uint16_t handler, uint8_t sp, uint16_t cycle_time) {}
void profile_jsr(uint16_t pc_dst, uint16_t pc_src, uint8_t sp) {}
void profile_rtx(uint8_t sp) {}
void profile_sample_finish(uint16_t cycle_time, uint16_t stolen_cycles) {}
void profile_sample_start(uint16_t pc) {}
void profile_shutdown(void) {}
void rs232drv_close(int fd) {}
int rs232drv_cmdline_options_init(void) { return 0; }
enum rs232handshake_in rs232drv_get_status(int fd) { return 0; }
int rs232drv_getc(int fd, uint8_t *b) { return -1; }
void rs232drv_init(void) {}
int rs232drv_putc(int fd, uint8_t b) { return -1; }
void rs232drv_reset(void) {}
int rs232drv_resources_init(void) { return 0; }
void rs232drv_resources_shutdown(void) {}
void rs232drv_set_bps(int fd, unsigned int bps) {}
int rs232drv_set_status(int fd, enum rs232handshake_out status) { return 0; }
void rsuser_change_timing(long cycles_per_sec) {}
int rsuser_cmdline_options_init(void) { return 0; }
void rsuser_init(long cycles_per_sec, void (*start_bit_trigger)(void), void (*byte_rx_func)(uint8_t)) {}
int rsuser_resources_init(void) { return 0; }
int sampler_cmdline_options_init(void) { return 0; }
uint8_t sampler_get_sample(int channel) { return 0x80; }
void sampler_reset(void) {}
int sampler_resources_init(void) { return 0; }
void sampler_resources_shutdown(void) {}
void sampler_start(int channels, char *devname) {}
void sampler_stop(void) {}
void screenshot_prepare_reopen(void) {}
int screenshot_record(void) { return 0; }
int screenshot_save(const char *drvname, const char *filename, struct video_canvas_s *canvas) { return -1; }
void screenshot_shutdown(void) {}
void screenshot_try_reopen(void) {}
void serial_realdevice_disable(void) {}
int serial_realdevice_enable(void) { return 0; }
int sid_cmdline_options_init(int sid_type) { return 0; }
void sid_cmdline_options_shutdown(void) {}
int tcbm_cmdline_options_init(void) { return 0; }
void ui_display_drive_current_image(unsigned int unit_number, unsigned int drive_number, const char *image) {}
void ui_display_drive_led(unsigned int drive_number, unsigned int drive_base, unsigned int led_pwm1, unsigned int led_pwm2) {}
void ui_display_drive_track(unsigned int drive_number, unsigned int drive_base, unsigned int half_track_number, unsigned int disk_side) {}
void ui_display_joyport(uint16_t *joyport) {}
void ui_display_reset(int device, int mode) {}
void ui_display_tape_control_status(int port, int control) {}
void ui_display_tape_counter(int port, int counter) {}
void ui_display_tape_current_image(int port, const char *image) {}
void ui_display_tape_motor_status(int port, int motor) { nw_tape_motor = motor; }
void ui_enable_drive_status(ui_drive_enable_t state, int *drive_led_color) {}
int ui_extend_image_dialog(void) { return 1; }
void ui_resources_shutdown(void) {}
void ui_set_tape_status(int port, int tape_status) {}
void ui_shutdown(void) {}
int vicii_cmdline_options_init(void) { return 0; }
