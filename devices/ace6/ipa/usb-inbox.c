/* Receives Fastboot records and hands complete archives to K90's watcher. */
#include <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include "UsbIpaProtocol.h"

#define INBOX "/private/var/tmp/ipa"
#define PARTIAL ".usb-ipa.part"

static int directory, output = -1;
static CC_SHA256_CTX digest;
static struct ace6_ipa_header current;
static uint64_t written;

static void
discard(void)
{
    if (output >= 0) {
        close(output);
        output = -1;
        unlinkat(directory, PARTIAL, 0);
    }
}

static int
receive_record(const uint8_t *record, size_t bytes)
{
    struct ace6_ipa_header header;
    if (bytes < sizeof(header)) {
        return EINVAL;
    }
    memcpy(&header, record, sizeof(header));
    if (header.magic != ACE6_IPA_MAGIC || !header.length || header.length > bytes - sizeof(header) ||
        header.total > ACE6_IPA_FILE_MAX || header.offset >= header.total ||
        header.length > header.total - header.offset) {
        return EINVAL;
    }
    if (header.offset == 0) {
        discard();
        output = openat(directory, PARTIAL, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
        if (output < 0) {
            return errno;
        }
        current = header;
        written = 0;
        CC_SHA256_Init(&digest);
    }
    if (output < 0 || header.offset != written || header.total != current.total ||
        memcmp(header.sha256, current.sha256, sizeof(header.sha256))) {
        return EINVAL;
    }
    const uint8_t *data = record + sizeof(header);
    for (size_t left = header.length; left;) {
        ssize_t count = write(output, data, left);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return count < 0 ? errno : EIO;
        }
        left -= (size_t)count;
        data += count;
    }
    CC_SHA256_Update(&digest, record + sizeof(header), header.length);
    written += header.length;
    if (written < header.total) {
        return 0;
    }

    uint8_t sum[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(sum, &digest);
    if (memcmp(sum, header.sha256, sizeof(sum))) {
        return EBADMSG;
    }
    if (fsync(output) != 0) {
        return errno;
    }
    char name[2 * sizeof(sum) + sizeof(".ipa")];
    for (size_t i = 0; i < sizeof(sum); i++) {
        snprintf(name + 2 * i, 3, "%02x", sum[i]);
    }
    strcpy(name + 2 * sizeof(sum), ".ipa");
    if (renameatx_np(directory, PARTIAL, directory, name, RENAME_EXCL) != 0) {
        return errno;
    }
    close(output);
    output = -1;
    fprintf(stderr, "ace6-usb-ipa: queued %s (%llu bytes)\n", name, (unsigned long long)written);
    return 0;
}

int
main(void)
{
    struct stat info;
    if (mkdir(INBOX, 0700) != 0 && errno != EEXIST) {
        perror(INBOX);
        return 1;
    }
    directory = open(INBOX, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
    if (directory < 0 || fstat(directory, &info) != 0 || info.st_uid != 0 || (info.st_mode & 0777) != 0700) {
        fprintf(stderr, "ace6-usb-ipa: inbox must be root-owned with mode 0700\n");
        return 1;
    }
    if (unlinkat(directory, PARTIAL, 0) != 0 && errno != ENOENT) {
        perror(PARTIAL);
        return 1;
    }

    static uint8_t record[ACE6_IPA_CHUNK_MAX];
    for (;;) {
        size_t length = sizeof(record);
        if (sysctlbyname(ACE6_IPA_MAILBOX, record, &length, NULL, 0) != 0) {
            if (errno == ENODATA || errno == EINTR) {
                usleep(10000);
                continue;
            }
            perror(ACE6_IPA_MAILBOX);
            break;
        }
        int result = receive_record(record, length);
        if (result) {
            fprintf(stderr, "ace6-usb-ipa: rejected record at byte %llu (%d)\n",
                (unsigned long long)written, result);
            discard();
        }
        if (sysctlbyname(ACE6_IPA_MAILBOX, NULL, NULL, &result, sizeof(result)) != 0) {
            perror(ACE6_IPA_MAILBOX);
            break;
        }
    }
    discard();
    return 1;
}
