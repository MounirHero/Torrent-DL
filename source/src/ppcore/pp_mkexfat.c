/*
 * pp_mkexfat.c — PS Play v1.005: native exFAT image builder.
 *
 * Writes a minimal but valid exFAT volume that ShadowMount (and any exFAT
 * reader) can mount. Layout, in 512-byte sectors:
 *
 *   sector 0        Main Boot Sector (VBR) + boot code + 0xAA55
 *   sectors 1..8    Main Extended Boot Sectors (8 × empty + signature)
 *   sector 9        OEM parameters (zeroed)
 *   sector 10       reserved
 *   sector 11       Main Boot checksum (repeated uint32 over sectors 0..10)
 *   sectors 12..23  Backup Boot region (same 12 sectors again)
 *   ...             FAT, then the cluster heap (bitmap, up-case, root dir, files)
 *
 * We lay the volume out ourselves: one FAT, a cluster heap holding the
 * allocation bitmap, the up-case table, the root directory and the files.
 * Everything is a whole number of clusters. The image is written in a
 * single streaming pass per region, so memory use stays flat even for
 * large games.
 *
 * Scope: files and nested directories, long names (UTF-16), correct
 * checksums (name hash, up-case table, boot region). No timestamps beyond
 * a fixed value, no fragmentation (every file is contiguous) — exactly what
 * a read-only mount needs.
 */

#include "pp_mkexfat.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECTOR 512u

/* ── small helpers ───────────────────────────────────────────────────────── */

static uint32_t up_pow2(uint32_t v)
{
    uint32_t p = 1;
    while (p < v) p <<= 1;
    return p;
}

/* exFAT up-case table: identity for everything except a..z → A..Z.
 * A compressed table would be smaller, but a full 65536-entry table is
 * simplest and always correct. 128 KiB on disk is negligible. */
static uint16_t *build_upcase(uint32_t *out_count, uint32_t *out_checksum)
{
    const uint32_t n = 65536;
    uint16_t *t = (uint16_t *)malloc(n * sizeof(uint16_t));
    if (!t) return NULL;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t c = (uint16_t)i;
        if (c >= 'a' && c <= 'z') c = (uint16_t)(c - 'a' + 'A');
        t[i] = c;
    }
    /* checksum: byte-wise rolling checksum over the little-endian table */
    uint32_t sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t lo = (uint8_t)(t[i] & 0xFF), hi = (uint8_t)(t[i] >> 8);
        sum = ((sum << 31) | (sum >> 1)) + lo; sum &= 0xFFFFFFFFu;
        sum = ((sum << 31) | (sum >> 1)) + hi; sum &= 0xFFFFFFFFu;
    }
    *out_count = n;
    *out_checksum = sum;
    return t;
}

/* exFAT name hash over the up-cased UTF-16 name */
static uint16_t name_hash(const uint16_t *name, int len)
{
    uint16_t h = 0;
    for (int i = 0; i < len; i++) {
        uint16_t c = name[i];
        if (c >= 'a' && c <= 'z') c = (uint16_t)(c - 'a' + 'A');
        uint8_t lo = (uint8_t)(c & 0xFF), hi = (uint8_t)(c >> 8);
        h = (uint16_t)(((h << 15) | (h >> 1)) + lo);
        h = (uint16_t)(((h << 15) | (h >> 1)) + hi);
    }
    return h;
}

/* UTF-8 → UTF-16LE (BMP only; non-BMP replaced with U+FFFD). Returns units. */
static int utf8_to_utf16(const char *s, uint16_t *out, int cap)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < cap) {
        uint32_t cp;
        if (*p < 0x80) { cp = *p++; }
        else if ((*p >> 5) == 0x6 && p[1]) { cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F); p += 2; }
        else if ((*p >> 4) == 0xE && p[1] && p[2]) {
            cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3;
        } else if ((*p >> 3) == 0x1E && p[1] && p[2] && p[3]) {
            cp = 0xFFFD; p += 4; /* non-BMP → replacement (exFAT names are BMP in practice) */
        } else { cp = 0xFFFD; p++; }
        if (cp > 0xFFFF) cp = 0xFFFD;
        out[n++] = (uint16_t)cp;
    }
    return n;
}

/* ── directory tree gathering ───────────────────────────────────────────── */

typedef struct Node {
    char       *path;      /* full source path (files only) */
    uint16_t    name[255]; /* UTF-16 name */
    int         name_len;
    int         is_dir;
    uint64_t    size;      /* file size (dirs: filled after layout) */
    uint32_t    first_clu; /* assigned during layout */
    uint32_t    clu_count;
    struct Node *children;
    int         child_count;
    int         child_cap;
} Node;

static int node_add_child(Node *parent, Node child)
{
    if (parent->child_count == parent->child_cap) {
        int nc = parent->child_cap ? parent->child_cap * 2 : 8;
        Node *n = (Node *)realloc(parent->children, (size_t)nc * sizeof(Node));
        if (!n) return -1;
        parent->children = n;
        parent->child_cap = nc;
    }
    parent->children[parent->child_count++] = child;
    return 0;
}

static int scan_dir(const char *dir, Node *node);

static int make_node(const char *base, const char *name, Node *out)
{
    memset(out, 0, sizeof(*out));
    char full[4096];
    snprintf(full, sizeof(full), "%s/%s", base, name);
    struct stat st;
    if (stat(full, &st) != 0) return -1;
    out->is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
    out->name_len = utf8_to_utf16(name, out->name, 255);
    if (out->is_dir) {
        if (scan_dir(full, out) != 0) return -1;
    } else {
        out->size = (uint64_t)st.st_size;
        out->path = strdup(full);
        if (!out->path) return -1;
    }
    return 0;
}

static int scan_dir(const char *dir, Node *node)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        Node child;
        if (make_node(dir, de->d_name, &child) != 0) { closedir(d); return -1; }
        if (node_add_child(node, child) != 0) { closedir(d); return -1; }
    }
    closedir(d);
    return 0;
}

static void free_node(Node *n)
{
    for (int i = 0; i < n->child_count; i++) free_node(&n->children[i]);
    free(n->children);
    free(n->path);
}

/* count of directory entries a node occupies in its parent's directory:
 * 1 (file/dir entry) + 1 (stream extension) + ceil(name_len/15) (name entries) */
static int node_dir_entries(const Node *n)
{
    int name_ents = (n->name_len + 14) / 15;
    if (name_ents < 1) name_ents = 1;
    return 2 + name_ents;
}

/* bytes a directory's entry set occupies (root adds bitmap+upcase+label = 3) */
static uint64_t dir_bytes(const Node *dir, int is_root)
{
    uint64_t ents = is_root ? 3 : 0; /* label, bitmap, upcase (root only) */
    for (int i = 0; i < dir->child_count; i++)
        ents += (uint64_t)node_dir_entries(&dir->children[i]);
    return ents * 32u;
}

/* ── layout: assign clusters to every file and directory ─────────────────── */

typedef struct {
    uint32_t cluster_bytes;
    uint32_t next_cluster;   /* next free cluster index (data heap is 2-based) */
    uint64_t total_data_clusters;
} Layout;

static uint32_t clusters_for(uint64_t bytes, uint32_t cluster_bytes)
{
    if (bytes == 0) return 0;
    return (uint32_t)((bytes + cluster_bytes - 1) / cluster_bytes);
}

/* Recursively assign first_clu/clu_count to dirs and files (depth-first).
 * Directory data (its entry set) is laid out first, then its children. */
static void layout_dir(Node *dir, int is_root, Layout *L)
{
    uint64_t db = dir_bytes(dir, is_root);
    uint32_t dc = clusters_for(db, L->cluster_bytes);
    if (dc == 0) dc = 1; /* a directory always has at least one cluster */
    dir->first_clu = L->next_cluster;
    dir->clu_count = dc;
    dir->size = (uint64_t)dc * L->cluster_bytes;
    L->next_cluster += dc;

    /* files first, then subdirectories (any order is valid) */
    for (int i = 0; i < dir->child_count; i++) {
        Node *c = &dir->children[i];
        if (!c->is_dir) {
            uint32_t cc = clusters_for(c->size, L->cluster_bytes);
            c->first_clu = cc ? L->next_cluster : 0;
            c->clu_count = cc;
            L->next_cluster += cc;
        }
    }
    for (int i = 0; i < dir->child_count; i++) {
        Node *c = &dir->children[i];
        if (c->is_dir) layout_dir(c, 0, L);
    }
}

/* ── writing ─────────────────────────────────────────────────────────────── */

typedef struct {
    FILE    *f;
    uint32_t cluster_bytes;
    uint32_t sectors_per_cluster;
    uint32_t fat_offset_sec;     /* sector where the FAT starts */
    uint32_t fat_length_sec;
    uint32_t heap_offset_sec;    /* sector where cluster 2 starts */
    uint32_t cluster_count;      /* total clusters in heap */
    uint64_t volume_sectors;
    pp_mkexfat_progress cb;
    void    *user;
    uint64_t bytes_total, bytes_done;
} Writer;

static int wr_at(Writer *w, uint64_t sector, const void *buf, size_t len)
{
    if (fseeko(w->f, (off_t)(sector * SECTOR), SEEK_SET) != 0) return -1;
    if (fwrite(buf, 1, len, w->f) != len) return -1;
    return 0;
}

/* write one file's data into its contiguous clusters, with progress */
static int write_file_data(Writer *w, const Node *n)
{
    if (n->clu_count == 0) return 0;
    FILE *in = fopen(n->path, "rb");
    if (!in) return -1;
    uint64_t base = (uint64_t)w->heap_offset_sec * SECTOR +
                    (uint64_t)(n->first_clu - 2) * w->cluster_bytes;
    if (fseeko(w->f, (off_t)base, SEEK_SET) != 0) { fclose(in); return -1; }
    char buf[65536];
    size_t r;
    uint64_t written = 0;
    while ((r = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, r, w->f) != r) { fclose(in); return -1; }
        written += r;
        w->bytes_done += r;
        if (w->cb && (written & 0xFFFFF) == 0)
            w->cb("Writing files", w->bytes_done, w->bytes_total, w->user);
    }
    fclose(in);
    /* pad the final cluster with zeros */
    uint64_t pad = (uint64_t)n->clu_count * w->cluster_bytes - n->size;
    static const char zeros[4096] = {0};
    while (pad > 0) {
        size_t chunk = pad > sizeof(zeros) ? sizeof(zeros) : (size_t)pad;
        if (fwrite(zeros, 1, chunk, w->f) != chunk) return -1;
        pad -= chunk;
    }
    return 0;
}

/* build a 32-byte entry set for one node into out (caller ensures capacity),
 * returns the number of 32-byte entries written. */
static int emit_file_entries(const Node *n, uint8_t *out)
{
    int name_ents = (n->name_len + 14) / 15;
    if (name_ents < 1) name_ents = 1;
    int total = 2 + name_ents;
    memset(out, 0, (size_t)total * 32);

    /* File directory entry (0x85) */
    uint8_t *fe = out;
    fe[0] = 0x85;
    fe[1] = (uint8_t)(1 + name_ents); /* secondary count */
    uint16_t attr = n->is_dir ? 0x0010 : 0x0020; /* DIRECTORY : ARCHIVE */
    fe[4] = (uint8_t)(attr & 0xFF);
    fe[5] = (uint8_t)(attr >> 8);
    /* timestamps left zero (valid; shows as 1980) */

    /* Stream extension entry (0xC0) */
    uint8_t *se = out + 32;
    se[0] = 0xC0;
    /* flags: bit0 AllocationPossible. We deliberately do NOT set bit1 (NoFatChain):
     * the PS5 exfatfs driver rejects NoFatChain entries whose FAT chain is absent
     * (EINVAL at mount). We write real contiguous FAT chains instead, so bit1=0. */
    se[1] = (n->clu_count > 0) ? 0x01 : 0x00;
    se[3] = (uint8_t)n->name_len;        /* NameLength */
    uint16_t nh = name_hash(n->name, n->name_len);
    se[4] = (uint8_t)(nh & 0xFF);
    se[5] = (uint8_t)(nh >> 8);
    uint64_t valid = n->is_dir ? n->size : n->size;
    uint64_t dlen  = n->is_dir ? n->size : n->size;
    memcpy(se + 8,  &valid, 8);          /* ValidDataLength */
    uint32_t fc = n->first_clu;
    memcpy(se + 20, &fc, 4);             /* FirstCluster */
    memcpy(se + 24, &dlen, 8);           /* DataLength */

    /* File name entries (0xC1), 15 UTF-16 units each */
    for (int e = 0; e < name_ents; e++) {
        uint8_t *ne = out + 32 * (2 + e);
        ne[0] = 0xC1;
        for (int k = 0; k < 15; k++) {
            int idx = e * 15 + k;
            uint16_t ch = idx < n->name_len ? n->name[idx] : 0;
            ne[2 + k * 2] = (uint8_t)(ch & 0xFF);
            ne[2 + k * 2 + 1] = (uint8_t)(ch >> 8);
        }
    }

    /* set entry-set checksum in the file entry (bytes 2..3) */
    uint16_t cs = 0;
    for (int i = 0; i < total * 32; i++) {
        if (i == 2 || i == 3) continue;
        cs = (uint16_t)(((cs << 15) | (cs >> 1)) + out[i]);
    }
    fe[2] = (uint8_t)(cs & 0xFF);
    fe[3] = (uint8_t)(cs >> 8);
    return total;
}

/* write a directory's entry set (recursively writing child dirs too) */
static int write_dir_entries(Writer *w, const Node *dir, int is_root,
                             uint32_t bitmap_clu, uint32_t upcase_clu,
                             uint32_t upcase_len_bytes, uint32_t upcase_checksum,
                             const uint16_t *vol_label, int vol_label_len)
{
    uint64_t cap = dir_bytes(dir, is_root);
    uint8_t *buf = (uint8_t *)calloc(1, (size_t)dir->clu_count * w->cluster_bytes);
    if (!buf) return -1;
    uint64_t off = 0;

    if (is_root) {
        /* Volume Label entry (0x83) */
        buf[off] = 0x83;
        buf[off + 1] = (uint8_t)vol_label_len;
        for (int i = 0; i < vol_label_len && i < 11; i++) {
            buf[off + 2 + i * 2] = (uint8_t)(vol_label[i] & 0xFF);
            buf[off + 2 + i * 2 + 1] = (uint8_t)(vol_label[i] >> 8);
        }
        off += 32;
        /* Allocation Bitmap entry (0x81) */
        buf[off] = 0x81;
        {
            uint32_t fc = bitmap_clu;
            uint64_t len = ((uint64_t)w->cluster_count + 7) / 8;
            memcpy(buf + off + 20, &fc, 4);
            memcpy(buf + off + 24, &len, 8);
        }
        off += 32;
        /* Up-case Table entry (0x82) */
        buf[off] = 0x82;
        {
            uint32_t fc = upcase_clu;
            uint64_t len = upcase_len_bytes;
            memcpy(buf + off + 4, &upcase_checksum, 4);
            memcpy(buf + off + 20, &fc, 4);
            memcpy(buf + off + 24, &len, 8);
        }
        off += 32;
    }

    for (int i = 0; i < dir->child_count; i++) {
        uint8_t ent[32 * 20];
        int ne = emit_file_entries(&dir->children[i], ent);
        memcpy(buf + off, ent, (size_t)ne * 32);
        off += (uint64_t)ne * 32;
    }
    (void)cap;

    /* write the directory's clusters */
    uint64_t base = (uint64_t)w->heap_offset_sec * SECTOR +
                    (uint64_t)(dir->first_clu - 2) * w->cluster_bytes;
    if (fseeko(w->f, (off_t)base, SEEK_SET) != 0) { free(buf); return -1; }
    if (fwrite(buf, 1, (size_t)dir->clu_count * w->cluster_bytes, w->f) !=
        (size_t)dir->clu_count * w->cluster_bytes) { free(buf); return -1; }
    free(buf);

    /* recurse into child directories */
    for (int i = 0; i < dir->child_count; i++) {
        const Node *c = &dir->children[i];
        if (c->is_dir) {
            if (write_dir_entries(w, c, 0, 0, 0, 0, 0, NULL, 0) != 0) return -1;
        } else {
            if (write_file_data(w, c) != 0) return -1;
        }
    }
    return 0;
}

/* ── boot region ─────────────────────────────────────────────────────────── */

static void fill_vbr(uint8_t *s, const Writer *w, uint32_t fat_offset,
                     uint32_t fat_length, uint32_t heap_offset,
                     uint32_t cluster_count, uint32_t root_cluster,
                     uint8_t spc_shift, uint8_t bps_shift)
{
    memset(s, 0, SECTOR);
    s[0] = 0xEB; s[1] = 0x76; s[2] = 0x90;              /* jump boot */
    memcpy(s + 3, "EXFAT   ", 8);                        /* FileSystemName */
    /* bytes 11..63 MustBeZero */
    uint64_t part_offset = 0;
    memcpy(s + 64, &part_offset, 8);
    memcpy(s + 72, &w->volume_sectors, 8);              /* VolumeLength */
    memcpy(s + 80, &fat_offset, 4);
    memcpy(s + 84, &fat_length, 4);
    memcpy(s + 88, &heap_offset, 4);                    /* ClusterHeapOffset */
    memcpy(s + 92, &cluster_count, 4);
    memcpy(s + 96, &root_cluster, 4);                   /* FirstClusterOfRootDirectory */
    uint32_t serial = 0x50535035;                        /* 'PSP5' */
    memcpy(s + 100, &serial, 4);
    s[104] = 0x00; s[105] = 0x01;                        /* FileSystemRevision 1.00 */
    /* VolumeFlags (106-107) = 0 */
    s[108] = bps_shift;                                  /* BytesPerSectorShift */
    s[109] = spc_shift;                                  /* SectorsPerClusterShift */
    s[110] = 1;                                          /* NumberOfFats */
    s[111] = 0x80;                                       /* DriveSelect */
    s[112] = 0;                                          /* PercentInUse (0 = unknown-ish) */
    /* 113..119 reserved */
    s[510] = 0x55; s[511] = 0xAA;                        /* boot signature */
}

/* compute and write the boot checksum sector (sector 11 / backup 23) */
static uint32_t boot_checksum(const uint8_t *sectors11, uint32_t nbytes)
{
    uint32_t sum = 0;
    for (uint32_t i = 0; i < nbytes; i++) {
        if (i == 106 || i == 107 || i == 112) continue; /* VolumeFlags + PercentInUse */
        sum = ((sum << 31) | (sum >> 1)) + sectors11[i];
    }
    return sum;
}

/* ── public builder ──────────────────────────────────────────────────────── */

/* v1.005: mark the last cluster of each object's contiguous run as end-of-chain.
 * Every node (file/dir) got a contiguous [first_clu .. first_clu+clu_count-1] run
 * in layout_dir(); the two system objects (bitmap, up-case) likewise. The default
 * FAT we built chains every cluster to the next, so we only need to cut the chain
 * at each object's final cluster. */
static void fat_terminate_runs(const Node *dir, uint32_t bitmap_clu,
                               uint32_t bitmap_clusters, uint32_t upcase_clu,
                               uint32_t upcase_clusters, uint32_t *fat)
{
    /* system runs (done once at the root call; harmless if repeated) */
    if (bitmap_clusters > 0) fat[bitmap_clu + bitmap_clusters - 1] = 0xFFFFFFFF;
    if (upcase_clusters > 0) fat[upcase_clu + upcase_clusters - 1] = 0xFFFFFFFF;

    /* this directory's own run */
    if (dir->clu_count > 0)
        fat[dir->first_clu + dir->clu_count - 1] = 0xFFFFFFFF;

    for (int i = 0; i < dir->child_count; i++) {
        const Node *c = &dir->children[i];
        if (c->is_dir) {
            fat_terminate_runs(c, 0, 0, 0, 0, fat); /* recurse; system runs already done */
        } else if (c->clu_count > 0) {
            fat[c->first_clu + c->clu_count - 1] = 0xFFFFFFFF;
        }
    }
}

int pp_mkexfat_build(const char *src_dir, const char *out_path,
                     const char *label, uint32_t cluster_bytes,
                     pp_mkexfat_progress cb, void *user)
{
    /* 1. scan the tree */
    Node root;
    memset(&root, 0, sizeof(root));
    root.is_dir = 1;
    if (scan_dir(src_dir, &root) != 0) return -1;

    /* total source bytes (for progress + sizing) */
    uint64_t data_bytes = 0;
    /* a stack-free recursive sum */
    /* (small helper inline) */
    /* We compute during layout instead; first pick a cluster size. */

    /* estimate total bytes by walking once */
    {
        /* iterative DFS */
        Node *stack[64]; int sp = 0; stack[sp++] = &root;
        while (sp) {
            Node *d = stack[--sp];
            for (int i = 0; i < d->child_count; i++) {
                Node *c = &d->children[i];
                if (c->is_dir) { if (sp < 64) stack[sp++] = c; }
                else data_bytes += c->size;
            }
        }
    }

    /* 2. choose cluster size
     * ShadowMount requires 64 KB clusters for manually built exFAT images
     * (smaller clusters cause a noticeable performance loss). We therefore
     * never go below 64 KB, and scale up for large games. */
    if (cluster_bytes == 0) {
        if (data_bytes < (4ull << 30)) cluster_bytes = 64 * 1024;       /* ShadowMount default */
        else if (data_bytes < (32ull << 30)) cluster_bytes = 256 * 1024;
        else cluster_bytes = 1024 * 1024;
    }
    if (cluster_bytes < 64 * 1024) cluster_bytes = 64 * 1024;  /* enforce ShadowMount minimum */
    cluster_bytes = up_pow2(cluster_bytes);
    if (cluster_bytes < SECTOR) cluster_bytes = SECTOR;

    /* 3. build up-case table */
    uint32_t upcase_count = 0, upcase_checksum = 0;
    uint16_t *upcase = build_upcase(&upcase_count, &upcase_checksum);
    if (!upcase) { free_node(&root); return -1; }
    uint64_t upcase_bytes = (uint64_t)upcase_count * 2;

    /* 4. layout the heap:
     *    cluster 2 = allocation bitmap
     *    next      = up-case table
     *    next      = root directory
     *    then files/subdirs */
    Layout L;
    L.cluster_bytes = cluster_bytes;
    L.next_cluster = 2;

    uint32_t bitmap_clu = L.next_cluster;
    /* bitmap size depends on cluster_count, which we don't know yet;
     * iterate twice: first a rough pass, then exact. One extra pass converges. */
    uint32_t cluster_count_guess = (uint32_t)((data_bytes / cluster_bytes) + 64);
    uint32_t bitmap_bytes = (cluster_count_guess + 7) / 8;
    uint32_t bitmap_clusters = clusters_for(bitmap_bytes, cluster_bytes);
    if (bitmap_clusters < 1) bitmap_clusters = 1;
    L.next_cluster += bitmap_clusters;

    uint32_t upcase_clu = L.next_cluster;
    uint32_t upcase_clusters = clusters_for(upcase_bytes, cluster_bytes);
    L.next_cluster += upcase_clusters;

    /* root + everything else */
    layout_dir(&root, 1, &L);
    uint32_t root_cluster = root.first_clu;

    uint32_t cluster_count = L.next_cluster - 2;
    /* recompute bitmap size now that we know cluster_count; if it grew,
     * the guess (+64 slack) covers typical cases. */
    bitmap_bytes = (cluster_count + 7) / 8;
    uint32_t bitmap_clusters2 = clusters_for(bitmap_bytes, cluster_bytes);
    if (bitmap_clusters2 > bitmap_clusters) {
        /* rare: redo layout with the bigger bitmap */
        L.cluster_bytes = cluster_bytes;
        L.next_cluster = 2;
        bitmap_clu = L.next_cluster;
        bitmap_clusters = bitmap_clusters2;
        L.next_cluster += bitmap_clusters;
        upcase_clu = L.next_cluster;
        L.next_cluster += upcase_clusters;
        /* reset assigned clusters */
        layout_dir(&root, 1, &L);
        root_cluster = root.first_clu;
        cluster_count = L.next_cluster - 2;
        bitmap_bytes = (cluster_count + 7) / 8;
    }

    /* 5. geometry */
    uint32_t spc = cluster_bytes / SECTOR;
    uint8_t spc_shift = 0; { uint32_t v = spc; while (v > 1) { v >>= 1; spc_shift++; } }
    uint8_t bps_shift = 9; /* 512 */

    /* FAT: one entry per cluster (4 bytes), covering clusters 0..(count+1).
     * We place the FAT at sector 24 (after main+backup boot = 24 sectors). */
    uint32_t fat_offset_sec = 24;
    uint64_t fat_entries = (uint64_t)cluster_count + 2;
    uint64_t fat_bytes = fat_entries * 4;
    uint32_t fat_length_sec = (uint32_t)((fat_bytes + SECTOR - 1) / SECTOR);
    /* align heap to a cluster boundary */
    uint32_t heap_offset_sec = fat_offset_sec + fat_length_sec;
    heap_offset_sec = (heap_offset_sec + spc - 1) / spc * spc;

    uint64_t volume_sectors = (uint64_t)heap_offset_sec +
                              (uint64_t)cluster_count * spc;

    /* 6. open output and size it */
    Writer w;
    memset(&w, 0, sizeof(w));
    w.f = fopen(out_path, "wb+");
    if (!w.f) { free(upcase); free_node(&root); return -1; }
    w.cluster_bytes = cluster_bytes;
    w.sectors_per_cluster = spc;
    w.fat_offset_sec = fat_offset_sec;
    w.fat_length_sec = fat_length_sec;
    w.heap_offset_sec = heap_offset_sec;
    w.cluster_count = cluster_count;
    w.volume_sectors = volume_sectors;
    w.cb = cb; w.user = user;
    w.bytes_total = data_bytes; w.bytes_done = 0;

    /* preallocate the image (sparse): seek to the end and write one byte */
    if (fseeko(w.f, (off_t)(volume_sectors * SECTOR - 1), SEEK_SET) != 0 ||
        fwrite("", 1, 1, w.f) != 1) { fclose(w.f); free(upcase); free_node(&root); return -1; }

    if (cb) cb("Preparing image", 0, data_bytes, user);

    /* 7. boot region (main @0, backup @12) */
    {
        uint8_t region[12 * SECTOR];
        memset(region, 0, sizeof(region));
        fill_vbr(region, &w, fat_offset_sec, fat_length_sec, heap_offset_sec,
                 cluster_count, root_cluster, spc_shift, bps_shift);
        /* extended boot sectors 1..8: end each with 0xAA550000 signature */
        for (int i = 1; i <= 8; i++) {
            region[i * SECTOR + 508] = 0x00; region[i * SECTOR + 509] = 0x00;
            region[i * SECTOR + 510] = 0x55; region[i * SECTOR + 511] = 0xAA;
        }
        /* sector 9 OEM params, 10 reserved: left zero */
        /* checksum over sectors 0..10 (11 * 512 bytes) into sector 11 */
        uint32_t cs = boot_checksum(region, 11 * SECTOR);
        uint32_t *chk = (uint32_t *)(region + 11 * SECTOR);
        for (uint32_t i = 0; i < SECTOR / 4; i++) chk[i] = cs;
        /* write main (sector 0) and backup (sector 12) */
        if (wr_at(&w, 0, region, sizeof(region)) != 0 ||
            wr_at(&w, 12, region, sizeof(region)) != 0) {
            fclose(w.f); free(upcase); free_node(&root); return -1;
        }
    }

    /* 8. FAT: mark clusters. With NoFatChain set on every file/dir, the FAT
     * only needs the two reserved entries and valid chains are not required;
     * but a conformant volume still fills media bytes. */
    {
        if (fseeko(w.f, (off_t)fat_offset_sec * SECTOR, SEEK_SET) != 0) {
            fclose(w.f); free(upcase); free_node(&root); return -1;
        }
        uint32_t e0 = 0xFFFFFFF8, e1 = 0xFFFFFFFF;
        fwrite(&e0, 4, 1, w.f);
        fwrite(&e1, 4, 1, w.f);
        /* v1.005: write real FAT chains. Every file/dir and the three system
         * regions (bitmap, up-case, root subtree) occupy a contiguous run of
         * clusters, so cluster c points to c+1, and the last of each run is
         * EOF (0xFFFFFFFF). Since the whole heap is allocated contiguously
         * cluster 2..(2+cluster_count-1), the chain is simply c -> c+1 for all
         * but we must terminate each OBJECT's run, not the whole heap.
         *
         * Build a FAT image in memory: default each entry to point to the next
         * cluster, then overwrite the last cluster of every object with EOF. */
        uint32_t nent = cluster_count + 2;
        uint32_t *fatbuf = (uint32_t *)calloc(nent, 4);
        if (!fatbuf) { fclose(w.f); free_node(&root); return -1; }
        fatbuf[0] = 0xFFFFFFF8; fatbuf[1] = 0xFFFFFFFF;
        /* default: every data cluster chains to the next */
        for (uint32_t c = 2; c < nent - 1; c++) fatbuf[c] = c + 1;
        if (nent > 2) fatbuf[nent - 1] = 0xFFFFFFFF;
        /* terminate each object's last cluster. Walk the tree + system runs. */
        fat_terminate_runs(&root, bitmap_clu, bitmap_clusters,
                           upcase_clu, upcase_clusters, fatbuf);
        /* seek back to FAT start (we are already there) and write it whole */
        if (fseeko(w.f, (off_t)fat_offset_sec * SECTOR, SEEK_SET) != 0) {
            free(fatbuf); fclose(w.f); free_node(&root); return -1;
        }
        fwrite(fatbuf, 4, nent, w.f);
        free(fatbuf);
    }

    /* 9. allocation bitmap: mark clusters 2..(2+cluster_count-1) as used.
     * Every cluster we laid out is contiguous and all are used. */
    {
        uint64_t bm_base = (uint64_t)heap_offset_sec * SECTOR +
                           (uint64_t)(bitmap_clu - 2) * cluster_bytes;
        if (fseeko(w.f, (off_t)bm_base, SEEK_SET) != 0) {
            fclose(w.f); free(upcase); free_node(&root); return -1;
        }
        uint32_t used = cluster_count; /* all clusters in the heap are allocated */
        uint8_t *bm = (uint8_t *)calloc(1, bitmap_bytes);
        if (!bm) { fclose(w.f); free(upcase); free_node(&root); return -1; }
        for (uint32_t i = 0; i < used; i++) bm[i / 8] |= (uint8_t)(1u << (i % 8));
        fwrite(bm, 1, bitmap_bytes, w.f);
        free(bm);
    }

    /* 10. up-case table */
    {
        uint64_t uc_base = (uint64_t)heap_offset_sec * SECTOR +
                           (uint64_t)(upcase_clu - 2) * cluster_bytes;
        if (fseeko(w.f, (off_t)uc_base, SEEK_SET) != 0) {
            fclose(w.f); free(upcase); free_node(&root); return -1;
        }
        fwrite(upcase, 2, upcase_count, w.f);
    }
    free(upcase);

    /* 11. volume label (UTF-16) */
    uint16_t vlabel[11];
    int vlabel_len = 0;
    if (label && *label) vlabel_len = utf8_to_utf16(label, vlabel, 11);
    if (vlabel_len == 0) { const char *d = "PS5GAME"; vlabel_len = utf8_to_utf16(d, vlabel, 11); }

    /* 12. directory entries + file data */
    if (write_dir_entries(&w, &root, 1, bitmap_clu, upcase_clu,
                          (uint32_t)upcase_bytes, upcase_checksum,
                          vlabel, vlabel_len) != 0) {
        fclose(w.f); free_node(&root); return -1;
    }

    if (cb) cb("Finalising", data_bytes, data_bytes, user);
    fflush(w.f);
    fclose(w.f);
    free_node(&root);
    return 0;
}

int pp_mkpfs_hook(const char *src_dir, const char *out_path, const char *label,
                  int compression_level, pp_mkexfat_progress cb, void *user)
{
    (void)src_dir; (void)out_path; (void)label; (void)compression_level;
    (void)cb; (void)user;
    /* Native PFS compression needs Sony's PFS library (what mkpfs wraps).
     * Not bundled yet — callers fall back to pp_mkexfat_build(). When a
     * native mkpfs ELF payload is wired in, invoke it from here. */
    return -1;
}
