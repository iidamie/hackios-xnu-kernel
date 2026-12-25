/* SPDX-License-Identifier: MIT */
/* PLQ110 registry snapshot and boot-local persist tree for apps_std and RFS. */
#define FRPC_REG_ROOT "/mnt/vendor/persist/sensors/registry"
#define FRPC_REG_BUNDLE_MAX (4u << 20)
#define FRPC_REG_FILE_MAX (1u << 20)
#define FRPC_REG_WRITES_MAX (4u << 20)
#define FRPC_REG_PATH_MAX 256u
#define FRPC_REG_ENTRIES 1024u
#define FRPC_REG_MAGIC 0x31525353u /* SSR1 */

static struct frpc_registry_entry {
	char path[FRPC_REG_PATH_MAX];
	const uint8_t *data;
	uint8_t *owned;
	uint32_t size, modified;
	bool dir;
} registry[FRPC_REG_ENTRIES];
static unsigned registry_count;
static uint32_t registry_owned;

static int
frpc_registry_path(const char *name, char *path, size_t cap, bool *writable)
{
	size_t used = 0;
	for (const char *p = name; *p;) {
		while (*p == '/') p++;
		const char *start = p;
		while (*p && *p != '/') p++;
		size_t len = p - start;
		if (!len || (len == 1 && start[0] == '.')) continue;
		if (len == 2 && start[0] == '.' && start[1] == '.') return EACCES;
		if (used + len + 2 > cap) return ENAMETOOLONG;
		path[used++] = '/';
		memcpy(path + used, start, len);
		used += len;
	}
	if (!used) return ENOENT;
	path[used] = '\0';
	size_t prefix = sizeof(FRPC_REG_ROOT) - 1;
	*writable = strncmp(path, FRPC_REG_ROOT, prefix) == 0 && path[prefix] == '/';
	return 0;
}

static struct frpc_registry_entry *
frpc_registry_find(const char *path)
{
	for (unsigned i = 0; i < registry_count; i++) {
		if (strcmp(registry[i].path, path) == 0) return &registry[i];
	}
	return NULL;
}

static int
frpc_registry_parent(const char *path)
{
	char parent[FRPC_REG_PATH_MAX];
	size_t len = (size_t)(strrchr(path, '/') - path);
	if (!len) return 0;
	memcpy(parent, path, len);
	parent[len] = '\0';
	struct frpc_registry_entry *entry = frpc_registry_find(parent);
	return entry ? (entry->dir ? 0 : ENOTDIR) : ENOENT;
}

static struct frpc_registry_entry *
frpc_registry_add(const char *path)
{
	unsigned i = 0;
	while (i < registry_count && registry[i].path[0]) i++;
	if (i >= FRPC_REG_ENTRIES) return NULL;
	if (i == registry_count) registry_count++;
	struct frpc_registry_entry *entry = &registry[i];
	strlcpy(entry->path, path, sizeof(entry->path));
	return entry;
}

static bool
frpc_registry_init(const uint8_t *data, uint64_t size)
{
	uint32_t header[2];
	if (!data || size < sizeof(header) || size > FRPC_REG_BUNDLE_MAX) return false;
	memcpy(header, data, sizeof(header));
	if (header[0] != FRPC_REG_MAGIC || !header[1] || header[1] > FRPC_REG_ENTRIES) return false;
	size_t at = sizeof(header);
	for (unsigned i = 0; i < header[1]; i++) {
		uint32_t fields[4];
		char canonical[FRPC_REG_PATH_MAX];
		bool writable;
		if (size - at < sizeof(fields)) return false;
		memcpy(fields, data + at, sizeof(fields));
		at += sizeof(fields);
		uint32_t type = fields[0], name = fields[1], bytes = fields[2];
		if (type > 1 || (type && bytes) || bytes > FRPC_REG_FILE_MAX ||
		    name < 2 || name > FRPC_REG_PATH_MAX || name > size - at || bytes > size - at - name ||
		    memchr(data + at, '\0', name) != data + at + name - 1) return false;
		const char *path = (const char *)data + at;
		if (frpc_registry_path(path, canonical, sizeof(canonical), &writable) || strcmp(path, canonical) ||
		    frpc_registry_parent(path) || frpc_registry_find(path)) return false;
		struct frpc_registry_entry *entry = frpc_registry_add(path);
		if (!entry) return false;
		entry->dir = type == 1;
		entry->data = data + at + name;
		entry->size = bytes;
		entry->modified = fields[3];
		at += name + bytes;
	}
	struct frpc_registry_entry *root = frpc_registry_find(FRPC_REG_ROOT);
	return at == size && root && root->dir;
}

static void
frpc_registry_drop_data(struct frpc_registry_entry *entry)
{
	if (entry->owned) {
		kfree_data(entry->owned, entry->size);
		registry_owned -= entry->size;
	}
	entry->owned = NULL;
	entry->data = NULL;
	entry->size = 0;
}

static void
frpc_registry_reset(void)
{
	for (unsigned i = 0; i < registry_count; i++) frpc_registry_drop_data(&registry[i]);
	memset(registry, 0, sizeof(registry));
	registry_count = 0;
}

static int
frpc_registry_load(const char *path, uint8_t **data, uint64_t *size)
{
	struct frpc_registry_entry *entry = frpc_registry_find(path);
	if (!entry) return ENOENT;
	if (entry->dir) return EISDIR;
	*data = entry->size ? kalloc_data(entry->size, Z_WAITOK) : NULL;
	if (entry->size && !*data) return ENOMEM;
	if (entry->size) memcpy(*data, entry->data, entry->size);
	*size = entry->size;
	return 0;
}

static int
frpc_registry_write(const char *path, const uint8_t *data, uint64_t len,
    uint64_t offset, bool append, bool create, bool truncate)
{
	struct frpc_registry_entry *entry = frpc_registry_find(path);
	if (!entry) {
		if (!create) return ENOENT;
		int error = frpc_registry_parent(path);
		if (error) return error;
	} else if (entry->dir) {
		return EISDIR;
	}
	uint32_t previous = entry && !truncate ? entry->size : 0;
	if (append) offset = previous;
	if (offset > FRPC_REG_FILE_MAX || len > FRPC_REG_FILE_MAX - offset) return EFBIG;
	uint32_t bytes = offset + len > previous ? (uint32_t)(offset + len) : previous;
	if (bytes > FRPC_REG_WRITES_MAX - registry_owned + (entry && entry->owned ? entry->size : 0)) return ENOSPC;
	uint8_t *copy = NULL;
	if (len) {
		copy = kalloc_data(bytes, Z_WAITOK | Z_ZERO);
		if (!copy) return ENOMEM;
		if (previous) memcpy(copy, entry->data, previous);
		memcpy(copy + offset, data, (size_t)len);
	}
	if (!entry) {
		entry = frpc_registry_add(path);
		if (!entry) {
			if (copy) kfree_data(copy, bytes);
			return ENOSPC;
		}
	}
	if (copy || truncate) frpc_registry_drop_data(entry);
	if (copy) {
		entry->data = entry->owned = copy;
		entry->size = bytes;
		registry_owned += bytes;
	}
	return 0;
}

static int
frpc_registry_stat(const char *path, struct apps_std_stat_wire *st)
{
	struct frpc_registry_entry *entry = frpc_registry_find(path);
	if (!entry) return ENOENT;
	*st = (struct apps_std_stat_wire){ .dev = 1,
	    .ino = (uint64_t)(entry - registry) + 1, .mode = entry->dir ? 0040755u : 0100644u,
	    .nlink = entry->dir ? 2u : 1u, .size = entry->size, .mtime = entry->modified };
	return 0;
}

static const char *
frpc_registry_child(const char *dir, size_t length, const char *path)
{
	if (strncmp(dir, path, length) != 0 || path[length] != '/') return NULL;
	const char *name = path + length + 1;
	return *name && !strchr(name, '/') ? name : NULL;
}

static int
frpc_registry_listdir(const char *path, uint8_t **out, uint32_t *length)
{
	struct frpc_registry_entry *entry = frpc_registry_find(path);
	if (!entry) return ENOENT;
	if (!entry->dir) return ENOTDIR;
	size_t prefix = strlen(path);
	uint32_t bytes = 0;
	for (unsigned i = 0; i < registry_count; i++) {
		const char *name = frpc_registry_child(path, prefix, registry[i].path);
		if (name) bytes += 6u + (uint32_t)strlen(name);
	}
	uint8_t *blob = bytes ? kalloc_data(bytes, Z_WAITOK) : NULL;
	if (bytes && !blob) return ENOMEM;
	uint32_t at = 0;
	for (unsigned i = 0; i < registry_count; i++) {
		const char *name = frpc_registry_child(path, prefix, registry[i].path);
		if (!name) continue;
		uint32_t ino = i + 1;
		uint8_t len = (uint8_t)strlen(name);
		memcpy(blob + at, &ino, 4);
		blob[at + 4] = len;
		memcpy(blob + at + 5, name, len + 1u);
		at += 6u + len;
	}
	*out = blob;
	*length = bytes;
	return 0;
}

static int
frpc_registry_unlink(const char *path)
{
	struct frpc_registry_entry *entry = frpc_registry_find(path);
	if (!entry) return ENOENT;
	if (entry->dir) return EISDIR;
	frpc_registry_drop_data(entry);
	memset(entry, 0, sizeof(*entry));
	return 0;
}

static int
frpc_registry_mkdir(const char *path)
{
	if (frpc_registry_find(path)) return EEXIST;
	int error = frpc_registry_parent(path);
	if (error) return error;
	struct frpc_registry_entry *entry = frpc_registry_add(path);
	if (!entry) return ENOSPC;
	entry->dir = true;
	return 0;
}


/* Registry writers close the temporary file before publishing it by rename. */
static int
frpc_registry_rename(const char *old, const char *new)
{
	struct frpc_registry_entry *src = frpc_registry_find(old), *dst = frpc_registry_find(new);
	if (!src) return ENOENT;
	if (src->dir || (dst && dst->dir)) return EISDIR;
	if (src == dst) return 0;
	int error = frpc_registry_parent(new);
	if (error) return error;
	if (dst) {
		frpc_registry_drop_data(dst);
		memset(dst, 0, sizeof(*dst));
	}
	strlcpy(src->path, new, sizeof(src->path));
	return 0;
}
