/* PS5SXP's helper: lifts the one PS5SXP process that sent it out of its sandbox, answers and ends. Nothing stays behind.
 *
 * PS5SXP writes its process ID over g_request and sends this ELF to the console's ELF loader (127.0.0.1:9021, PS5Elevate.cpp),
 * which runs it with kernel access and gives it the connection as stdout. The rights are the ones the PS5SX2 Helper gives (jb.c).
 * Copyright (C) 2026 swordpdf. SPDX-License-Identifier: GPL-3.0-or-later */
#include <dirent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>

#include <ps5/kernel.h>
#include <ps5/klog.h>

#define MARKER "PS5SXP-ELEVATE-V1 pid="
__attribute__((used)) volatile char g_request[64] = MARKER;

static int answer(const char *text, int code) {
	klog_printf("[PS5SXP helper] %s\n", text);
	printf("%s\n", text);
	fflush(stdout);
	return code;
}

/* Only an app's process, and only while PS5SXP's sandbox is there. */
static int is_ps5sxp(int pid) {
	int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid };
	static char buf[16384]; /* the console's kinfo_proc is larger than the SDK's */
	size_t len = sizeof(buf);
	if (sysctl(mib, 4, buf, &len, NULL, 0) != 0 || len < offsetof(struct kinfo_proc, ki_comm) + sizeof(((struct kinfo_proc *)0)->ki_comm))
		return 0;
	const struct kinfo_proc *kp = (const struct kinfo_proc *)buf;
	if (kp->ki_pid != pid || strncmp(kp->ki_comm, "eboot.bin", sizeof(kp->ki_comm)) != 0)
		return 0;
	int found = 0;
	DIR *d = opendir("/mnt/sandbox");
	for (struct dirent *e; d && (e = readdir(d));)
		found |= strncmp(e->d_name, "PPSA99403_", 10) == 0;
	if (d)
		closedir(d);
	return found;
}

int main(void) {
	char request[sizeof(g_request)];
	for (size_t i = 0; i < sizeof(request); i++)
		request[i] = g_request[i];
	request[sizeof(request) - 1] = 0;
	const int pid = atoi(request + sizeof(MARKER) - 1);
	if (pid <= 1 || !is_ps5sxp(pid))
		return answer("failed: the process isn't PS5SXP", 1);

	const intptr_t ucred = kernel_get_proc_ucred(pid);
	const intptr_t root = kernel_get_root_vnode();
	if (!ucred || !root)
		return answer("failed: no kernel access", 1);
	const uint32_t no_groups = 0;
	uint8_t caps[16], attrs[32];
	memset(caps, 0xff, sizeof(caps));
	if (kernel_set_ucred_uid(pid, 0) != 0)
		return answer("failed: the user ID", 1);
	kernel_set_ucred_ruid(pid, 0);
	kernel_set_ucred_svuid(pid, 0);
	kernel_set_ucred_rgid(pid, 0);
	kernel_set_ucred_svgid(pid, 0);
	kernel_copyin(&no_groups, ucred + 0x10, sizeof(no_groups));
	if (kernel_set_ucred_authid(pid, UINT64_C(0x4801000000000013)) != 0 || kernel_set_ucred_caps(pid, caps) != 0)
		return answer("failed: the rights", 1);
	if (kernel_get_ucred_attrs(pid, attrs) == 0) {
		attrs[3] |= 0x80;
		kernel_set_ucred_attrs(pid, attrs);
	}
	if (kernel_set_proc_rootdir(pid, root) != 0 || kernel_set_proc_jaildir(pid, root) != 0)
		return answer("failed: the root folder", 1);
	return answer("elevated", 0);
}
