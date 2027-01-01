/* SPDX-License-Identifier: MIT */
#include <miscfs/devfs/devfs.h>
#include <sys/conf.h>
#include <sys/fcntl.h>
#include <sys/ioccom.h>
#include <sys/kauth.h>
#include <sys/proc.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode.h>
#include "Ace6UfcsProvider.h"

_Static_assert(ACE6_UFCS_PROVIDER_IOCTL == _IOW('U', 1, struct ace6_ufcs_provider_reply), "Darwin provider ABI");

static LCK_GRP_DECLARE(ufcs_provider_group, "ace6-ufcs-provider");
static LCK_MTX_DECLARE(ufcs_provider_lock, &ufcs_provider_group);
static struct ace6_ufcs_provider ufcs_provider;
static pid_t ufcs_provider_pid;
static bool ufcs_provider_online;

static int
ufcs_provider_open(dev_t dev __unused, int flags, int type __unused, struct proc *p)
{
	if ((flags & (FREAD | FWRITE)) != (FREAD | FWRITE) || suser(kauth_cred_get(), NULL)) return EACCES;
	/* devfs permits only root to open. The launcher drops privileges after
	 * open. Subsequent operations belong to that same process. */
	lck_mtx_lock(&ufcs_provider_lock);
	int error = !ufcs_provider_online ? ENXIO : ufcs_provider.open ? EBUSY : 0;
	if (!error) {
		ufcs_provider.open = true;
		ufcs_provider_pid = proc_pid(p);
	}
	lck_mtx_unlock(&ufcs_provider_lock);
	return error;
}

static int
ufcs_provider_close(dev_t dev __unused, int flags __unused, int type __unused, struct proc *p __unused)
{
	lck_mtx_lock(&ufcs_provider_lock);
	ace6_ufcs_provider_close(&ufcs_provider);
	ufcs_provider_pid = 0;
	wakeup(&ufcs_provider);
	lck_mtx_unlock(&ufcs_provider_lock);
	return 0;
}

static int
ufcs_provider_read(dev_t dev __unused, struct uio *uio, int flags)
{
	struct ace6_ufcs_provider_command command = { 0 };
	if (uio_resid(uio) != sizeof(command)) return EINVAL;
	pid_t pid = proc_pid(current_proc());
	int error = 0;
	bool issued = false, exit = false;
	lck_mtx_lock(&ufcs_provider_lock);
	while (!error && ufcs_provider_online && ufcs_provider.open && ufcs_provider_pid == pid) {
		if ((issued = ace6_ufcs_provider_issue(&ufcs_provider, &command))) break;
		if (ufcs_provider.issued && ufcs_provider.phase != UFCS_PROVIDER_ISSUED) {
			if (!ufcs_provider.exit_read) exit = ufcs_provider.exit_read = true;
			break;
		}
		if (flags & IO_NDELAY) { error = EAGAIN; break; }
		error = msleep(&ufcs_provider, &ufcs_provider_lock, PZERO | PCATCH, "ace6-ufcs-provider", NULL);
	}
	if (!error && (!ufcs_provider.open || ufcs_provider_pid != pid)) error = EBADF;
	if (!error && !ufcs_provider_online) error = ENXIO;
	lck_mtx_unlock(&ufcs_provider_lock);
	if (error || (!issued && !exit)) return error;
	return uiomove((char *)&command, sizeof(command), uio);
}

static int
ufcs_provider_ioctl(dev_t dev __unused, u_long cmd, caddr_t data, int flags __unused, struct proc *p)
{
	if (cmd != ACE6_UFCS_PROVIDER_IOCTL) return ENOTTY;
	struct ace6_ufcs_provider_reply *reply = (void *)data;
	lck_mtx_lock(&ufcs_provider_lock);
	int error = EBADF;
	if (ufcs_provider_online && ufcs_provider_pid == proc_pid(p))
		error = ace6_ufcs_provider_submit(&ufcs_provider, reply) ? 0 : ECANCELED;
	if (!error) wakeup(&ufcs_provider);
	ace6_ufcs_clear(reply, sizeof(*reply));
	lck_mtx_unlock(&ufcs_provider_lock);
	return error;
}

static struct cdevsw ufcs_provider_cdev = {
	.d_open = ufcs_provider_open, .d_close = ufcs_provider_close, .d_read = ufcs_provider_read,
	.d_write = eno_rdwrt, .d_ioctl = ufcs_provider_ioctl, .d_stop = eno_stop,
	.d_reset = eno_reset, .d_select = eno_select, .d_mmap = eno_mmap, .d_strategy = eno_strat, .d_type = 0,
};

static bool
battery_ufcs_provider_start(void)
{
	static void *node;
	if (!node) {
		int major = cdevsw_add(-1, &ufcs_provider_cdev);
		if (major < 0) return false;
		node = devfs_make_node(makedev(major, 0), DEVFS_CHAR, UID_ROOT, GID_WHEEL, 0600,
		    "hakios-ufcs-provider");
		if (!node) {
			cdevsw_remove(major, &ufcs_provider_cdev);
			return false;
		}
	}
	lck_mtx_lock(&ufcs_provider_lock);
	ufcs_provider_online = true;
	lck_mtx_unlock(&ufcs_provider_lock);
	return true;
}

static void
battery_ufcs_provider_clear(bool stop)
{
	lck_mtx_lock(&ufcs_provider_lock);
	ace6_ufcs_provider_clear(&ufcs_provider);
	if (stop) ufcs_provider_online = false;
	wakeup(&ufcs_provider);
	lck_mtx_unlock(&ufcs_provider_lock);
}

static bool
battery_ufcs_provider_request(struct ace6_ufcs_session_id session)
{
	lck_mtx_lock(&ufcs_provider_lock);
	bool queued = ufcs_provider_online && ace6_ufcs_provider_queue(&ufcs_provider, session);
	if (queued) wakeup(&ufcs_provider);
	lck_mtx_unlock(&ufcs_provider_lock);
	return queued;
}

static int
battery_ufcs_provider_result(struct ace6_ufcs_session_id session, struct ace6_ufcs_provider_reply *reply)
{
	lck_mtx_lock(&ufcs_provider_lock);
	int error = ECANCELED;
	if (ace6_ufcs_provider_take(&ufcs_provider, session, reply)) error = 0;
	else if (ace6_ufcs_same_session(ufcs_provider.session, session) &&
	    (ufcs_provider.phase == UFCS_PROVIDER_QUEUED || ufcs_provider.phase == UFCS_PROVIDER_ISSUED))
		error = EAGAIN;
	lck_mtx_unlock(&ufcs_provider_lock);
	return error;
}
