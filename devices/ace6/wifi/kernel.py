"""Connect the pinned K90 Wi-Fi stack to the Ace 6 XNU board services."""
from pathlib import Path
import shutil


REVISION = 'c8102945b3dde58a0210a275eac86b1642b3060b'


def stage_wifi(reference, src, edit, drivers, loader, gic):
    if (reference / 'wifi-revision').read_text().strip() != REVISION:
        raise ValueError('unrecognized K90 Wi-Fi source revision')
    ath12k = reference / 'xnu-deps/build/ath12k/out/ath12k.o'
    if b'ace6-wifi: station using en0 factory address' not in ath12k.read_bytes():
        raise ValueError('rebuild the PLQ110 station address fix with wifi/prepare-k90.py')
    files = reference / 'xnu/files'
    mhi = src / 'bsd/dev/mhi'
    shutil.copytree(files / 'bsd/dev/mhi', mhi, dirs_exist_ok=True)
    annibale = src / 'bsd/dev/annibale'
    for path in (files / 'bsd/sys').glob('annibale*.h'):
        if path.name != 'annibale_rpmh.h':
            shutil.copyfile(path, src / 'bsd/sys' / path.name)
    for path in (files / 'bsd/dev/annibale').glob('annibale_awdl*.h'):
        shutil.copyfile(path, annibale / path.name)
    units = sorted(mhi.glob('*.c'))
    for name in ('apple80211', 'apps_smmu', 'lx', 'net', 'qmi', 'qrtr', 'sta'):
        path = annibale / f'annibale_{name}.c'
        shutil.copyfile(files / path.relative_to(src), path)
        units.append(path)
    header = 'annibale_apps_smmu_private.h'
    shutil.copyfile(files / 'bsd/dev/annibale' / header, annibale / header)
    wlan = src / 'iokit/Kernel/AnnibaleWLAN.cpp'
    shutil.copyfile(files / wlan.relative_to(src), wlan)
    units.append(wlan)

    # Run the same PCIe sequence at the PLQ110's factory voltages and reuse common's buses.
    power = mhi / 'mhi_pcie_power.c'
    edit(power, [
        ('#define printf mhi_pcie_say', '''#include <kern/locks.h>
extern lck_mtx_t hakios_aop_mailbox_lock;
extern void hakios_spmi_lock(void);
extern void hakios_spmi_unlock(void);
#define annibale_spmi_lock hakios_spmi_lock
#define annibale_spmi_unlock hakios_spmi_unlock
#define printf mhi_pcie_say'''),
        ('\t{ "ldok6", "card vdd-wlan-ant-share (L6K)", 1800, 1800000, 1800000, true },\n', ''),
        ('954, 932000, 1000000', '932, 932000, 1000000'),
        ('1866, 1864000, 2000000', '1856, 1856000, 2000000'),
        ('\t\tchar source[16] = "";', '\t\tchar source[16] = "board";'),
        ('uint32_t smps_hpm = 0;', 'uint32_t smps_hpm = 1;'),
        ('uint32_t pdc = 0;', 'uint32_t pdc = 1;'),
        ('if (PE_parse_boot_argn("pcie_aop_pdc", &pdc, sizeof(pdc)) && pdc != 0) {',
         '(void)PE_parse_boot_argn("pcie_aop_pdc", &pdc, sizeof(pdc));\n\t\tif (pdc != 0) {'),
        ('\t\t\taop_pdc();', '\t\t\tlck_mtx_lock(&hakios_aop_mailbox_lock);\n'
         '\t\t\taop_pdc();\n\t\t\tlck_mtx_unlock(&hakios_aop_mailbox_lock);'),
        ('\tuint32_t status = 0;\n\n\tfor (unsigned i = 0; i < 2000 && !(status & 1); i++) {\n'
         '\t\tstatus = rd(channel + 0x08);\n\t\tsleep_us(1);\n\t}',
         '\tuint64_t start = mach_absolute_time(), interval;\n\tuint32_t status;\n\n'
         '\tnanoseconds_to_absolutetime(2 * NSEC_PER_MSEC, &interval);\n'
         '\tdo {\n\t\tstatus = rd(channel + 0x08);\n'
         '\t} while (!(status & 1) && mach_absolute_time() - start < interval);'),
    ])
    messages = (
        ('rf', 's3g.v', 'upval', 1856), ('rf', 's3g.v', 'dwnval', 1844),
        ('rf', 's7i.v', 'upval', 1316), ('rf', 's7i.v', 'dwnval', 972),
        ('rf', 's1d.m', 'enable', 1), ('rf', 's1d.v', 'enable', 1),
        ('rf', 's1d.v', 'upval', 916), ('rf', 's1d.v', 'dwnval', 880),
        ('bb', 's4d.v', 'upval', 976), ('bb', 's4d.v', 'dwnval', 536),
        ('bb', 's5f.m', 'enable', 1), ('bb', 's5f.v', 'enable', 1),
        ('bb', 's5f.v', 'upval', 932), ('bb', 's5f.v', 'dwnval', 444),
    )
    source = power.read_text()
    start = source.index('\n', source.index('pdc_messages[]'))
    end = source.index('\n};', start)
    pdc = ''.join(f'\n\t"{{class: wlan_pdc, ss: {ss}, res: {rail}, {key}: {value}}}",'
                  for ss, rail, key, value in messages)
    power.write_text(source[:start] + pdc + source[end:])

    # PCIe stream routing shares the apps SMMU with common's other clients.
    edit(annibale / 'annibale_apps_smmu.c', [
        ('static LCK_GRP_DECLARE(apps_smmu_group, "annibale-apps-smmu");\n'
         'static LCK_MTX_DECLARE(apps_smmu_lock, &apps_smmu_group);',
         'extern lck_mtx_t hakios_smmu_lock;'),
        ('lck_mtx_lock(&apps_smmu_lock);', 'lck_mtx_lock(&hakios_smmu_lock);'),
        ('lck_mtx_unlock(&apps_smmu_lock);', 'lck_mtx_unlock(&hakios_smmu_lock);'),
    ])

    pcie = mhi / 'mhi_pcie.c'
    edit(pcie, [
        ('\t} else if (strcmp(last, "m3.bin") == 0) {',
         '\t} else if (strcmp(last, "qdss_trace_config_v2.cfg") == 0) {\n'
         '\t\tfile = last;\n\t} else if (strcmp(last, "m3.bin") == 0) {'),
        ('static bool ep_alive, link_up;', 'static bool ep_alive, link_up;\nstatic unsigned ace6_wifi_state;'),
        ('ep_alive && ep_device == WCN7850_DEVICE', 'ep_alive && ep_vendor == 0x17cb && ep_device == WCN7850_DEVICE'),
        ('\tif (power && readable) {\n\t\tannibale_bt_start();\n\t}\n', ''),
        ('\tthread_terminate(current_thread());', '\t__atomic_store_n(&ace6_wifi_state, 2, __ATOMIC_RELEASE);\n'
         '\tthread_terminate(current_thread());'),
        ('uint32_t steps, bt = 0;', 'uint32_t steps = 10;\n\tuint64_t low = 0, mb = 0;'),
        ('!PE_parse_boot_argn("pcie", &steps, sizeof(steps)) || steps == 0',
         '!PE_parse_boot_argn("ace6_wifi", &steps, sizeof(steps)) || steps != 1 ||\n'
         '\t    !PE_parse_boot_argn("lowdma", &low, sizeof(low)) ||\n'
         '\t    !PE_parse_boot_argn("lowdma_mb", &mb, sizeof(mb)) ||\n'
         '\t    mb != 128 || low == 0 || low + (mb << 20) > 0x100000000ULL'),
        ('\tPE_parse_boot_argn("pcie_pause", &pause_s, sizeof(pause_s));\n'
         '\tPE_parse_boot_argn("pcie_power", &power, sizeof(power));\n'
         '\tif (PE_parse_boot_argn("bt", &bt, sizeof(bt)) && bt >= 4) {\n'
         '\t\tannibale_bt_ios_early();\n\t}\n\tif (steps > 10) {\n\t\tsteps = 10;\n\t}',
         '\tunsigned idle = 0;\n'
         '\tif (!__atomic_compare_exchange_n(&ace6_wifi_state, &idle, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;\n'
         '\tsteps = 10;\n\tpower = 1;\n\tannibale_lx_net_early();'),
        ('\t\tthread_deallocate(thread);\n\t}\n}', '\t\tthread_deallocate(thread);\n\t} else {\n'
         '\t\t__atomic_store_n(&ace6_wifi_state, 2, __ATOMIC_RELEASE);\n\t}\n}'),
        ('void\nmhi_pcie_init(void)', 'extern void annibale_lx_net_early(void);\n\nvoid\nmhi_pcie_init(void)'),
    ])
    with pcie.open('a') as file:
        file.write((Path(__file__).parent / 'Return.inc').read_text())
    fw = mhi / 'mhi_pcie_fw.c'
    edit(fw, [('\tannibale_bt_start();\n', ''),
              ('\tannibale_dpa_record_smrs(smrs, smmu_streams);\n', ''),
              ('if (!PE_parse_boot_argn("pcie_rddm", &on, sizeof(on)) || on == 0) {',
               'on = 1;\n\t(void)PE_parse_boot_argn("pcie_rddm", &on, sizeof(on));\n\tif (on == 0) {'),
              ('static struct ring cmd, ul, dl;', '''static struct ring cmd, ul, dl;
enum { IPCR_IDLE, IPCR_RUNNING, IPCR_STOPPING };
static unsigned ipcr_state;
bool ace6_mhi_stop(void);

bool
ace6_mhi_stop(void)
{
	lck_mtx_lock(&ul_lock);
	unsigned running = IPCR_RUNNING;
	__atomic_compare_exchange_n(&ipcr_state, &running, IPCR_STOPPING,
	    false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
	lck_mtx_unlock(&ul_lock);
	thread_wakeup((event_t)&dl);
	for (unsigned wait = 0; wait < 250; ++wait) {
		if (__atomic_load_n(&ipcr_state, __ATOMIC_ACQUIRE) == IPCR_IDLE)
			return true;
		ms(1);
	}
	printf("ace6-wifi: MHI worker did not stop before the deadline\\n");
	return false;
}'''),
              ('\tif (ul_pending >= IPCR_ELEMENTS - 1) {',
               '\tif (__atomic_load_n(&ipcr_state, __ATOMIC_ACQUIRE) != IPCR_RUNNING) {\n'
               '\t\tlck_mtx_unlock(&ul_lock);\n\t\treturn ENETDOWN;\n\t}\n'
               '\tif (ul_pending >= IPCR_ELEMENTS - 1) {'),
              ('\tfor (;;) {\n\t\tunsigned moved = events(0) + events(1);',
               '\twhile (__atomic_load_n(&ipcr_state, __ATOMIC_ACQUIRE) == IPCR_RUNNING) {\n'
               '\t\tunsigned moved = events(0) + events(1);'),
              ('\t\tthread_block(THREAD_CONTINUE_NULL);\n\t}\n}',
               '\t\tthread_block(THREAD_CONTINUE_NULL);\n\t}\n'
               '\t__atomic_store_n(&ipcr_state, IPCR_IDLE, __ATOMIC_RELEASE);\n}'),
              ('\tannibale_qrtr_attach(ipcr_send);',
               '\t__atomic_store_n(&ipcr_state, IPCR_RUNNING, __ATOMIC_RELEASE);\n'
               '\tannibale_qrtr_attach(ipcr_send);'),
              ('\tif (kernel_thread_start(ipcr_thread, NULL, &thread) != KERN_SUCCESS) {',
               '\tif (kernel_thread_start(ipcr_thread, NULL, &thread) != KERN_SUCCESS) {\n'
               '\t\t__atomic_store_n(&ipcr_state, IPCR_IDLE, __ATOMIC_RELEASE);')])

    # Keep the WLFW wire milestones visible even if ath12k never reports ready.
    qmi = annibale / 'annibale_qmi.c'
    edit(qmi, [
        ('#define os_log(...)     printf(__VA_ARGS__)',
         'extern void mhi_pcie_say(const char *, ...) __printflike(1, 2);\n'
         '#define os_log(...)     mhi_pcie_say(__VA_ARGS__)'),
        ('\tif (type == QMI_RESPONSE) {',
         '\t/* WLFW FW_READY (0x38), M3_INFO (0x3c) and QDSS_CONFIG (0x44). */\n'
         '\tif (message == 0x38 || message == 0x3c || message == 0x44) {\n'
         '\t\tos_log("ace6-wifi: WLFW rx msg=%#x type=%u txn=%u bytes=%zu\\n", message, type, id, length);\n'
         '\t}\n\tif (type == QMI_RESPONSE) {'),
        ('\terror = s->transport->send(s->port, node, port, buffer, (size_t)length);',
         '\terror = s->transport->send(s->port, node, port, buffer, (size_t)length);\n'
         '\tif (msg_id == 0x3c || msg_id == 0x44) {\n'
         '\t\tos_log("ace6-wifi: WLFW %s tx txn=%u error=%d\\n",\n'
         '\t\t    msg_id == 0x3c ? "M3_INFO" : "QDSS_CONFIG", txn->id, error);\n\t}'),
    ])

    edit(annibale / 'annibale_net.c', [
        ('\tannibale_virtio_net_init();\n', ''),
        ('static uint32_t net_trace, net_names;', 'static uint32_t net_trace, net_names;\n\n' +
         Path(__file__).with_name('DhcpTrace.inc').read_text()),
        ('\tif (sent) {\n\t\tnet_count.sent++;', '''\tif (__atomic_load_n(&ace6_dhcp_trace, __ATOMIC_RELAXED)) {
\t\tace6_trace_dhcp_output(packet, length, sent);
\t}
\tif (sent) {
\t\tnet_count.sent++;'''),
        ('\tif (!net_input(net_ifp, frame, length)) {', '''\tbool delivered = net_input(net_ifp, frame, length);
\tif (__atomic_load_n(&ace6_dhcp_trace, __ATOMIC_RELAXED)) {
\t\tace6_trace_dhcp(false, delivered, frame, length);
\t}
\tif (!delivered) {'''),
        ('\tifnet_event(ifp, header);', '''	errno_t error = ifnet_event(ifp, header);
	if (__atomic_load_n(&ace6_dhcp_trace, __ATOMIC_RELAXED) && ifp == net_ifp) {
		annibale_wifi_tell("ace6-wifi: en0 link %s, DL event result=%d\\n",
		    code == KEV_DL_LINK_ON ? "up" : "down", error);
	}'''),
    ])
    sta = annibale / 'annibale_sta.c'
    edit(sta, [
        ('#define STANDING_PATH', '''/* Optional one-boot qualification network from the auxiliary RAM image. */
extern const uint8_t *annibale_image_file(const char *, const char *, uint64_t *, int *);
extern void ace6_wifi_trace_dhcp(void);
static bool ace6_wifi_test_network;

#define STANDING_PATH'''),
        ('if (what == NULL || what->ssid_length == 0 || what->ssid_length > sizeof(what->ssid)) {',
         'if (ace6_wifi_test_network || what == NULL || what->ssid_length == 0 ||\n'
         '\t    what->ssid_length > sizeof(what->ssid)) {'),
        ('sta_load_standing(struct annibale_sta_join *out)\n{', '''sta_load_standing(struct annibale_sta_join *out)
{
	uint64_t length = 0;
	if (annibale_image_file("fw", "ace6-wifi-test.plist", &length, NULL) != NULL) {
		ace6_wifi_test_network = true;
		ace6_wifi_trace_dhcp();
		annibale_wifi_tell("ace6-wifi: CoreWiFi owns the RAM-only test association\\n");
		return false;
	}'''),
        ('\t\t\terror = ops->scan(&scan);', r'''            if (ace6_wifi_test_network && scan.ssid_length && !scan.frequency_count) {
                /* The station worker consumes the hint once, only for the requested SSID. */
                static bool used_hint;
                uint64_t size = 0;
                const uint8_t *hint = used_hint ? NULL :
                    annibale_image_file("fw", "ace6-wifi-scan.bin", &size, NULL);
                if (hint && size == 2u + scan.ssid_length &&
                    memcmp(hint + 2, scan.ssid, scan.ssid_length) == 0) {
                    unsigned frequency = hint[0] | (hint[1] << 8);
                    if (frequency >= 2412 && frequency <= 7125) {
                        used_hint = true;
                        scan.frequency_count = 1;
                        scan.frequencies[0] = (uint16_t)frequency;
                        annibale_wifi_tell("ace6-wifi: preferred directed scan at %u MHz\n", frequency);
                    }
                }
            }
            error = ops->scan(&scan);'''),
        ('\t\t\terror = ops->power(power_on);',
         '\t\t\tif (ace6_wifi_test_network) annibale_wifi_tell("ace6-wifi: station power=%d\\n", power_on);\n'
         '\t\t\terror = ops->power(power_on);'),
        ('\t\t\tops->leave();',
         '\t\t\tif (ace6_wifi_test_network) annibale_wifi_tell("ace6-wifi: station leave requested\\n");\n'
         '\t\t\tops->leave();'),
    ])
    qrtr = annibale / 'annibale_qrtr.c'
    text = qrtr.read_text()
    end = text.index('\n\t\tlck_mtx_lock(&qrtr_lock);', text.index('annibale_mpss_discovery_add(counter, 1);'))
    start = text.rindex('\n\t\tif (', 0, text.index('annibale_mpss_discovery_add(counter, 1);'))
    qrtr.write_text(text[:start] + text[end:])

    bridge = annibale / 'annibale_lx.c'
    edit(bridge, [('uint32_t value = 0;', '''uint32_t value = (strcmp(name, "wifi_station") == 0 ||
        strcmp(name, "wifi_hostcap") == 0 || strcmp(name, "wifi_mlo") == 0);
    uint32_t override = 0;'''),
        ('PE_parse_boot_argn(name, &value, sizeof(value))', 'PE_parse_boot_argn(name, &override, sizeof(override))'),
        ('\t\treturn value;\n\t}\n\treturn 0;', '\t\treturn override;\n\t}\n\treturn value;')])

    with gic.open('a') as file:
        file.write((Path(__file__).parent / 'GicReport.inc').read_text())
    edit(drivers, [('extern void ace6_ufs_init(void);', 'extern void ace6_ufs_init(void);\nextern void mhi_pcie_init(void);'),
                   ('\t\thakios_ace6_gpu_inputs_init();', '\t\thakios_ace6_gpu_inputs_init();\n\t\tmhi_pcie_init();')])
    edit(loader, [('extern void hakios_wifi_stop(void);', 'extern void hakios_wifi_stop(void);\n'
                   'extern void ace6_wifi_stop(void);\nextern bool ace6_wifi_quiesce(void);'),
                  ('\t\tace6_ufs_end_run(host_requested);', '\t\tace6_wifi_stop();\n'
                   '\t\tace6_ufs_end_run(host_requested);'),
                  ('\tdirect_usb_exit(direct_packet.text, os_atomic_load(&direct_exit_bytes, acquire));', '''
	const bool wlan_safe = ace6_wifi_quiesce();
	uint32_t exit_bytes = os_atomic_load(&direct_exit_bytes, acquire);
	if (!exit_bytes && !quiescing) {
		exit_bytes = (uint32_t)loader_log_snapshot(direct_packet.text, sizeof(direct_packet.text), false);
	}
	direct_usb_exit(direct_packet.text, exit_bytes);'''.lstrip('\n')),
                  ('\thakios_wifi_quiesce();', '\tif (!wlan_safe) loader_reset_unquiesced();\n'
                   '\thakios_wifi_quiesce();')])
    return units
