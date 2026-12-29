#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "header/stdlib/string.h"
#include "header/filesystem/ext2.h"

const uint8_t fs_signature[BLOCK_SIZE] = {
    'C', 'o', 'u', 'r', 's', 'e', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',  ' ',
    'D', 'e', 's', 'i', 'g', 'n', 'e', 'd', ' ', 'b', 'y', ' ', ' ', ' ', ' ',  ' ',
    'L', 'a', 'b', ' ', 'S', 'i', 's', 't', 'e', 'r', ' ', 'I', 'T', 'B', ' ',  ' ',
    'M', 'a', 'd', 'e', ' ', 'w', 'i', 't', 'h', ' ', '<', '3', ' ', ' ', ' ',  ' ',
    '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '2', '0', '2', '5', '\n',
    [BLOCK_SIZE-2] = 'O',
    [BLOCK_SIZE-1] = 'k',
};

static struct EXT2Superblock superblock;
static struct EXT2BlockGroupDescriptorTable bgd_table;

static void sync_superblock(void);
static void sync_bgd_table(void);
static uint32_t alloc_single_block(uint32_t preferred_bgd);

char *get_entry_name(void *entry){
    return (char *)entry + sizeof(struct EXT2DirectoryEntry);
}

struct EXT2DirectoryEntry *get_directory_entry(void *ptr, uint32_t offset) {
    if (ptr == NULL || offset >= BLOCK_SIZE) {
        return NULL;
    }
    return (struct EXT2DirectoryEntry *)((uint8_t *)ptr + offset);
}

struct EXT2DirectoryEntry *get_next_directory_entry(struct EXT2DirectoryEntry *entry) {
    if (entry == NULL || entry->rec_len == 0) {
        return NULL;
    }
    return (struct EXT2DirectoryEntry *)((uint8_t *)entry + entry->rec_len);
}

uint16_t get_entry_record_len(uint8_t name_len) {
    uint32_t raw_len = (uint32_t)sizeof(struct EXT2DirectoryEntry) + name_len;
    return (uint16_t)((raw_len + 3u) & ~3u);
}

uint32_t get_dir_first_child_offset(void *ptr){
    if(ptr == NULL) return 0;
    
    // Get current directory
    struct EXT2DirectoryEntry *dot = get_directory_entry(ptr,0);
    if(dot == NULL) return 0;

    // Get parent
    struct EXT2DirectoryEntry *dotdot = get_next_directory_entry(dot);
    if(dotdot == NULL) return 0;
    
    // Get first child
    struct EXT2DirectoryEntry *first_child = get_next_directory_entry(dotdot);
    if(first_child == NULL) return dot->rec_len + dotdot->rec_len;

    return (uint32_t)((uint8_t *)first_child - (uint8_t *)ptr);
}

uint32_t inode_to_bgd(uint32_t inode){
    if(inode == 0) return 0;
    return (inode - 1) / INODES_PER_GROUP;
}

uint32_t inode_to_local(uint32_t inode){
    if(inode == 0) return 0;
    return (inode - 1) % INODES_PER_GROUP;
}

static uint32_t read_inode_data(const struct EXT2Inode *node, void *dst, uint32_t max_bytes) {
    if (node == NULL || dst == NULL) return 0;

    uint32_t to_copy = (node->i_size < max_bytes) ? node->i_size : max_bytes;
    uint8_t *out = (uint8_t *)dst;
    uint32_t copied = 0;
    struct BlockBuffer buf;

    /* Direct blocks 0..11 */
    for (uint32_t i = 0; i < 12 && copied < to_copy; i++) {
        uint32_t blk = node->i_block[i];
        if (blk == 0) break;
        read_blocks(&buf, blk, 1);
        uint32_t chunk = (to_copy - copied < BLOCK_SIZE) ? (to_copy - copied) : BLOCK_SIZE;
        memcpy(out + copied, buf.buf, chunk);
        copied += chunk;
    }

    /* Single indirect block 12 */
    if (copied < to_copy && node->i_block[12] != 0) {
        struct BlockBuffer ind;
        read_blocks(&ind, node->i_block[12], 1);
        uint32_t *ptrs = (uint32_t *)ind.buf;
        for (uint32_t j = 0; j < (BLOCK_SIZE / 4) && copied < to_copy; j++) {
            if (ptrs[j] == 0) break;
            read_blocks(&buf, ptrs[j], 1);
            uint32_t chunk = (to_copy - copied < BLOCK_SIZE) ? (to_copy - copied) : BLOCK_SIZE;
            memcpy(out + copied, buf.buf, chunk);
            copied += chunk;
        }
    }

    /* Double indirect block 13 */
    if (copied < to_copy && node->i_block[13] != 0) {
        struct BlockBuffer dind, ind;
        read_blocks(&dind, node->i_block[13], 1);
        uint32_t *dptrs = (uint32_t *)dind.buf;
        for (uint32_t k = 0; k < (BLOCK_SIZE / 4) && copied < to_copy; k++) {
            if (dptrs[k] == 0) break;
            read_blocks(&ind, dptrs[k], 1);
            uint32_t *ptrs = (uint32_t *)ind.buf;
            for (uint32_t j = 0; j < (BLOCK_SIZE / 4) && copied < to_copy; j++) {
                if (ptrs[j] == 0) break;
                read_blocks(&buf, ptrs[j], 1);
                uint32_t chunk = (to_copy - copied < BLOCK_SIZE) ? (to_copy - copied) : BLOCK_SIZE;
                memcpy(out + copied, buf.buf, chunk);
                copied += chunk;
            }
        }
    }

    return copied;
}

void init_directory_table(struct EXT2Inode *node, uint32_t inode, uint32_t parent_inode) {
    if (node == NULL || node->i_block[0] == 0) {
        return;
    }

    struct BlockBuffer buf;
    memset(buf.buf, 0, BLOCK_SIZE);

    /* "." entry at offset 0 */
    struct EXT2DirectoryEntry *dot = (struct EXT2DirectoryEntry *)buf.buf;
    dot->inode     = inode;
    dot->rec_len   = get_entry_record_len(1);   /* 12 */
    dot->name_len  = 1;
    dot->file_type = EXT2_FT_DIR;
    get_entry_name(dot)[0] = '.';

    /* ".." entry immediately after "." */
    struct EXT2DirectoryEntry *dotdot =
        (struct EXT2DirectoryEntry *)((uint8_t *)buf.buf + dot->rec_len);
    dotdot->inode     = parent_inode;
    dotdot->rec_len   = (uint16_t)(BLOCK_SIZE - dot->rec_len); /* 500 */
    dotdot->name_len  = 2;
    dotdot->file_type = EXT2_FT_DIR;
    char *dotdot_name = get_entry_name(dotdot);
    dotdot_name[0] = '.';
    dotdot_name[1] = '.';

    /* Update inode metadata for a 1-block directory */
    node->i_size   = BLOCK_SIZE;
    node->i_blocks = 1;

    /* Write the directory block to its allocated block on disk */
    write_blocks(&buf, node->i_block[0], 1);
}

bool is_empty_storage(void){
    struct BlockBuffer boot_sector;
    read_blocks(&boot_sector, BOOT_SECTOR, 1);
    return memcmp(boot_sector.buf,fs_signature, sizeof(fs_signature)) != 0;
}

void create_ext2(void){
    struct BlockBuffer buf;
    
    // Write to memory
    memset(buf.buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, fs_signature, BLOCK_SIZE);
    write_blocks(&buf, BOOT_SECTOR, 1);


    // Initialize superblock
    superblock.s_inodes_count = INODES_PER_GROUP * GROUPS_COUNT;
    superblock.s_blocks_count = DISK_SPACE / BLOCK_SIZE;

    superblock.s_r_blocks_count     = 0;
    superblock.s_free_blocks_count  = 8044; /* 1002 + 7*1006 */
    superblock.s_free_inodes_count  = (INODES_PER_GROUP * GROUPS_COUNT) - 1;   /* 895 */
    superblock.s_first_data_block   = 1;
    superblock.s_first_ino          = 1;

    superblock.s_blocks_per_group = BLOCKS_PER_GROUP;

    superblock.s_frags_per_group = BLOCKS_PER_GROUP;

    superblock.s_inodes_per_group = INODES_PER_GROUP;

    superblock.s_magic = EXT2_SUPER_MAGIC;

    superblock.s_prealloc_blocks     = 0;
    superblock.s_prealloc_dir_blocks = 0;

    // Write superblock to block 1
    memset(buf.buf,0,BLOCK_SIZE);
    memcpy(buf.buf,&superblock,sizeof(struct EXT2Superblock));
    write_blocks(&buf,1,1);

    // Set BGD table
    memset(&bgd_table,0,sizeof(struct EXT2BlockGroupDescriptorTable));
    for(uint32_t g = 0; g < GROUPS_COUNT;g++){
        uint32_t base = (g == 0) ? 3 : (g * BLOCKS_PER_GROUP);

        bgd_table.table[g].bg_block_bitmap = base;
        bgd_table.table[g].bg_inode_bitmap = base + 1;
        bgd_table.table[g].bg_inode_table  = base + 2;

        if (g == 0) {
            bgd_table.table[g].bg_free_blocks_count = BLOCKS_PER_GROUP - 22; /* 1002 */
            bgd_table.table[g].bg_free_inodes_count = INODES_PER_GROUP - 1;  /* 111 */
            bgd_table.table[g].bg_used_dirs_count   = 1;
        } else {
            bgd_table.table[g].bg_free_blocks_count = BLOCKS_PER_GROUP - 18; /* 1006 */
            bgd_table.table[g].bg_free_inodes_count = INODES_PER_GROUP;      /* 112 */
            bgd_table.table[g].bg_used_dirs_count   = 0;
        }
        bgd_table.table[g].bg_pad = 0;
        bgd_table.table[g].bg_reserved[0] = 0;
        bgd_table.table[g].bg_reserved[1] = 0;
        bgd_table.table[g].bg_reserved[2] = 0;
    }

     /* Write BGD table to block 2 */
    memset(buf.buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, &bgd_table, sizeof(bgd_table));
    write_blocks(&buf, 2, 1);

    /* 4. Initialize block bitmap, inode bitmap, and zero inode table per group */
    for (uint32_t g = 0; g < GROUPS_COUNT; g++) {
        /* Block bitmap */
        memset(buf.buf, 0, BLOCK_SIZE);
        if (g == 0) {
            /* Blocks 0..21 used: bytes 0..1 = 0xFF, byte 2 = bits 16..21 (0x3F) */
            buf.buf[0] = 0xFF;
            buf.buf[1] = 0xFF;
            buf.buf[2] = 0x3F;
        } else {
            /* Blocks 0..17 used: bytes 0..1 = 0xFF, byte 2 = bits 16..17 (0x03) */
            buf.buf[0] = 0xFF;
            buf.buf[1] = 0xFF;
            buf.buf[2] = 0x03;
        }
        write_blocks(&buf, bgd_table.table[g].bg_block_bitmap, 1);

        /* Inode bitmap */
        memset(buf.buf, 0, BLOCK_SIZE);
        if (g == 0) {
            buf.buf[0] = 0x01; /* inode 1 (root) allocated */
        }
        write_blocks(&buf, bgd_table.table[g].bg_inode_bitmap, 1);

        /* Zero inode table (16 blocks) */
        memset(buf.buf, 0, BLOCK_SIZE);
        for (uint32_t b = 0; b < INODES_TABLE_BLOCK_COUNT; b++) {
            write_blocks(&buf, bgd_table.table[g].bg_inode_table + b, 1);
        }
    }

     /* 5. Create root directory at block 21 and root inode (inode 1) */
    uint32_t root_dir_block = 21;
    memset(buf.buf, 0, BLOCK_SIZE);

    /* "." entry */
    struct EXT2DirectoryEntry *dot = (struct EXT2DirectoryEntry *)buf.buf;
    dot->inode     = 1;
    dot->rec_len   = 12;
    dot->name_len  = 1;
    dot->file_type = EXT2_FT_DIR;
    buf.buf[sizeof(struct EXT2DirectoryEntry)] = '.';

    /* ".." entry */
    struct EXT2DirectoryEntry *dotdot = (struct EXT2DirectoryEntry *)(buf.buf+12);
    dotdot->inode     = 1;
    dotdot->rec_len   = BLOCK_SIZE - 12;
    dotdot->name_len  = 2;
    dotdot->file_type = EXT2_FT_DIR;
    char *dotdot_name = (char *)dotdot + sizeof(struct EXT2DirectoryEntry);
    dotdot_name[0] = '.';
    dotdot_name[1] = '.';

    write_blocks(&buf,root_dir_block,1);

    /* Build root inode in memory, then write to inode table (block 5) */
    struct EXT2Inode root_inode;
    memset(&root_inode, 0, sizeof(root_inode));
    root_inode.i_mode  = EXT2_S_IFDIR | 0x1FF; /* 0777 */
    root_inode.i_size  = BLOCK_SIZE;
    root_inode.i_blocks = 1;
    root_inode.i_block[0] = root_dir_block;

    memset(buf.buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, &root_inode, sizeof(struct EXT2Inode));
    write_blocks(&buf, bgd_table.table[0].bg_inode_table, 1);
}

void initialize_filesystem_ext2(void) {
    if (is_empty_storage()) {
        create_ext2();
    } else {
        struct BlockBuffer buf;
        read_blocks(&buf, 1, 1);
        memcpy(&superblock, buf.buf, sizeof(struct EXT2Superblock));

        read_blocks(&buf, 2, 1);
        memcpy(&bgd_table, buf.buf, sizeof(struct EXT2BlockGroupDescriptorTable));
    }
}

static bool read_inode(uint32_t inode_num, struct EXT2Inode *out_inode) {
    if (inode_num == 0 || out_inode == NULL) {
        return false;
    }
    if (inode_num > INODES_PER_GROUP * GROUPS_COUNT) {
        return false;
    }

    uint32_t bgd_idx = inode_to_bgd(inode_num);
    uint32_t local   = inode_to_local(inode_num);

    uint32_t block_in_table = local / INODES_PER_TABLE;
    uint32_t slot_in_block  = local % INODES_PER_TABLE;

    uint32_t disk_block = bgd_table.table[bgd_idx].bg_inode_table + block_in_table;
    uint32_t byte_off   = slot_in_block * INODE_SIZE;

    struct BlockBuffer buf;
    read_blocks(&buf, disk_block, 1);
    memcpy(out_inode, buf.buf + byte_off, INODE_SIZE);
    return true;
}

/* ---------- internal helpers ---------- */

static bool find_dir_entry(uint32_t parent_inode,
                           const char *name, uint8_t name_len,
                           bool match_type, uint8_t want_file_type,
                           struct EXT2DirectoryEntry *out_entry) {
    struct EXT2Inode dir;
    if (!read_inode(parent_inode, &dir)) return false;
    if (!(dir.i_mode & EXT2_S_IFDIR)) return false;

    for (uint32_t b = 0; b < dir.i_blocks && b < 12; b++) {
        uint32_t blk = dir.i_block[b];
        if (blk == 0) break;

        struct BlockBuffer buf;
        read_blocks(&buf, blk, 1);

        uint32_t offset = 0;
        while (offset + sizeof(struct EXT2DirectoryEntry) <= BLOCK_SIZE) {
            struct EXT2DirectoryEntry *e = get_directory_entry(buf.buf, offset);
            if (e == NULL || e->rec_len == 0) break;

            if (e->inode != 0 &&
                e->name_len == name_len &&
                memcmp(get_entry_name(e), name, name_len) == 0 &&
                (!match_type || e->file_type == want_file_type)) {
                if (out_entry) *out_entry = *e;
                return true;
            }
            offset += e->rec_len;
        }
    }
    return false;
}

static bool add_dir_entry(uint32_t parent_inode,
                          const char *name, uint8_t name_len,
                          uint32_t child_inode, uint8_t file_type) {
    struct EXT2Inode dir;
    if (!read_inode(parent_inode, &dir)) return false;
    if (!(dir.i_mode & EXT2_S_IFDIR)) return false;

    uint16_t needed = get_entry_record_len(name_len);

    /* Try to fit into existing direct blocks */
    for (uint32_t b = 0; b < dir.i_blocks && b < 12; b++) {
        uint32_t blk = dir.i_block[b];
        if (blk == 0) break;

        struct BlockBuffer buf;
        read_blocks(&buf, blk, 1);

        uint32_t offset = 0;
        while (offset + sizeof(struct EXT2DirectoryEntry) <= BLOCK_SIZE) {
            struct EXT2DirectoryEntry *e = get_directory_entry(buf.buf, offset);
            if (e == NULL || e->rec_len == 0) break;

            uint16_t min_len = get_entry_record_len(e->name_len);
            if (e->rec_len > min_len &&
                (uint16_t)(e->rec_len - min_len) >= needed) {

                uint16_t old_rec = e->rec_len;
                e->rec_len = min_len;

                struct EXT2DirectoryEntry *ne =
                    (struct EXT2DirectoryEntry *)((uint8_t *)e + min_len);
                ne->inode     = child_inode;
                ne->rec_len   = (uint16_t)(old_rec - min_len);
                ne->name_len  = name_len;
                ne->file_type = file_type;
                memcpy(get_entry_name(ne), name, name_len);

                write_blocks(&buf, blk, 1);
                return true;
            }
            offset += e->rec_len;
        }
    }

    /* No space in existing direct blocks: allocate a new directory block */
    if (dir.i_blocks >= 12) return false; /* lab dirs fit in direct blocks */

    uint32_t new_blk = alloc_single_block(inode_to_bgd(parent_inode));
    if (new_blk == 0) return false;

    struct BlockBuffer newbuf;
    memset(newbuf.buf, 0, BLOCK_SIZE);

    struct EXT2DirectoryEntry *ne = (struct EXT2DirectoryEntry *)newbuf.buf;
    ne->inode     = child_inode;
    ne->rec_len   = BLOCK_SIZE;
    ne->name_len  = name_len;
    ne->file_type = file_type;
    memcpy(get_entry_name(ne), name, name_len);

    write_blocks(&newbuf, new_blk, 1);

    dir.i_block[dir.i_blocks] = new_blk;
    dir.i_blocks++;
    dir.i_size += BLOCK_SIZE;
    sync_node(&dir, parent_inode);
    return true;
}

/* ---------- 1. is_directory_empty ---------- */
bool is_directory_empty(uint32_t inode) {
    struct EXT2Inode dir;
    if (!read_inode(inode, &dir)) return true;
    if (!(dir.i_mode & EXT2_S_IFDIR)) return true;
    if (dir.i_block[0] == 0) return true;

    struct BlockBuffer buf;
    read_blocks(&buf, dir.i_block[0], 1);

    uint32_t off = get_dir_first_child_offset(buf.buf);
    if (off >= BLOCK_SIZE) return true;

    struct EXT2DirectoryEntry *child = get_directory_entry(buf.buf, off);
    return child == NULL || child->inode == 0;
}

/* ---------- 2. read_directory ---------- */
int8_t read_directory(struct EXT2DriverRequest *prequest) {
    if (prequest == NULL) return -1;

    struct EXT2Inode parent;
    if (!read_inode(prequest->parent_inode, &parent) ||
        !(parent.i_mode & EXT2_S_IFDIR)) {
        return 3; /* parent invalid */
    }

    struct EXT2DirectoryEntry entry;
    if (!find_dir_entry(prequest->parent_inode, prequest->name,
                        prequest->name_len, true, EXT2_FT_DIR, &entry)) {
        /* Distinguish "exists as a file" (1) from "not found" (2) */
        if (find_dir_entry(prequest->parent_inode, prequest->name,
                           prequest->name_len, false, 0, &entry)) {
            return 1; /* exists, but not a folder */
        }
        return 2; /* folder not found */
    }

    struct EXT2Inode dir;
    if (!read_inode(entry.inode, &dir) || !(dir.i_mode & EXT2_S_IFDIR)) {
        return 1;
    }

    if (prequest->buffer_size < dir.i_size) {
        return -1; /* buffer too small */
    }

    read_inode_data(&dir, prequest->buf, prequest->buffer_size);
    return 0;
}

/* ---------- 3. read ---------- */
int8_t read(struct EXT2DriverRequest request) {
    struct EXT2Inode parent;
    if (!read_inode(request.parent_inode, &parent) ||
        !(parent.i_mode & EXT2_S_IFDIR)) {
        return 4; /* parent invalid */
    }

    struct EXT2DirectoryEntry entry;
    if (!find_dir_entry(request.parent_inode, request.name,
                        request.name_len, true, EXT2_FT_REG_FILE, &entry)) {
        /* check if entry exists as folder to distinguish not-found vs not-file */
        if (find_dir_entry(request.parent_inode, request.name,
                           request.name_len, false, 0, &entry)) {
            return 1; /* exists but is not a file */
        }
        return 3; /* file not found */
    }

    if (entry.file_type == EXT2_FT_DIR) {
        return 1; /* not a file */
    }

    struct EXT2Inode file;
    if (!read_inode(entry.inode, &file)) {
        return -1;
    }
    if (!(file.i_mode & EXT2_S_IFREG)) {
        return 1;
    }

    if (request.buffer_size < file.i_size) {
        return 2; /* buffer not enough */
    }

    read_inode_data(&file, request.buf, request.buffer_size);
    return 0;
}

/* ---------- 4. write ---------- */
int8_t write(struct EXT2DriverRequest *request) {
    if (request == NULL) return -1;

    struct EXT2Inode parent;
    if (!read_inode(request->parent_inode, &parent) ||
        !(parent.i_mode & EXT2_S_IFDIR)) {
        return 2; /* invalid parent */
    }

    bool is_dir = (request->buffer_size == 0);
    uint8_t want_type = is_dir ? EXT2_FT_DIR : EXT2_FT_REG_FILE;

    struct EXT2DirectoryEntry existing;
    if (find_dir_entry(request->parent_inode, request->name,
                       request->name_len, true, want_type, &existing)) {
        return 1; /* file/folder already exist */
    }

    uint32_t new_inode_num = allocate_node();
    if (new_inode_num == 0) return -1;

    struct EXT2Inode node;
    memset(&node, 0, sizeof(node));
    node.i_mode = is_dir ? (EXT2_S_IFDIR | 0x1FF)
                         : (EXT2_S_IFREG | 0x1FF);

    if (is_dir) {
        node.i_size = BLOCK_SIZE;
        /* allocate one block for the directory table */
        struct BlockBuffer zero;
        memset(zero.buf, 0, BLOCK_SIZE);
        allocate_node_blocks(zero.buf, &node, inode_to_bgd(new_inode_num));
        init_directory_table(&node, new_inode_num, request->parent_inode);

        uint32_t g = inode_to_bgd(new_inode_num);
        bgd_table.table[g].bg_used_dirs_count++;
        sync_bgd_table();
    } else {
        node.i_size = request->buffer_size;
        allocate_node_blocks(request->buf, &node, inode_to_bgd(new_inode_num));
    }

    sync_node(&node, new_inode_num);

    if (!add_dir_entry(request->parent_inode, request->name,
                       request->name_len, new_inode_num, want_type)) {
        deallocate_node(new_inode_num);
        return -1;
    }

    return 0;
}

/* ---------- 5. delete ---------- */
int8_t delete(struct EXT2DriverRequest request) {
    struct EXT2Inode parent;
    if (!read_inode(request.parent_inode, &parent) ||
        !(parent.i_mode & EXT2_S_IFDIR)) {
        return 3;
    }

    uint8_t want_type = request.is_directory ? EXT2_FT_DIR : EXT2_FT_REG_FILE;

    struct EXT2Inode dir_inode;
    if (!read_inode(request.parent_inode, &dir_inode)) return 3;

    /* Pass 1: locate entry without modifying disk */
    bool found = false;
    uint32_t found_inode = 0;
    uint32_t found_blk = 0;
    uint32_t found_offset = 0;

    for (uint32_t b = 0; b < dir_inode.i_blocks && b < 12 && !found; b++) {
        uint32_t blk = dir_inode.i_block[b];
        if (blk == 0) break;
        struct BlockBuffer buf;
        read_blocks(&buf, blk, 1);
        uint32_t offset = 0;
        while (offset + sizeof(struct EXT2DirectoryEntry) <= BLOCK_SIZE) {
            struct EXT2DirectoryEntry *e = get_directory_entry(buf.buf, offset);
            if (e == NULL || e->rec_len == 0) break;
            if (e->inode != 0 &&
                e->name_len == request.name_len &&
                memcmp(get_entry_name(e), request.name, request.name_len) == 0 &&
                e->file_type == want_type) {
                found = true;
                found_inode = e->inode;
                found_blk = blk;
                found_offset = offset;
                break;
            }
            offset += e->rec_len;
        }
    }

    if (!found) return 1; /* not found */

    /* Check emptiness BEFORE removing entry from parent */
    if (request.is_directory) {
        if (!is_directory_empty(found_inode)) return 2;
    }

    /* Pass 2: remove entry from parent directory block */
    struct BlockBuffer buf;
    read_blocks(&buf, found_blk, 1);
    uint32_t offset = 0;
    struct EXT2DirectoryEntry *prev = NULL;
    while (offset + sizeof(struct EXT2DirectoryEntry) <= BLOCK_SIZE) {
        struct EXT2DirectoryEntry *e = get_directory_entry(buf.buf, offset);
        if (e == NULL || e->rec_len == 0) break;
        if (offset == found_offset) {
            if (prev != NULL) {
                prev->rec_len = (uint16_t)(prev->rec_len + e->rec_len);
            } else {
                e->inode = 0;
            }
            write_blocks(&buf, found_blk, 1);
            break;
        }
        prev = e;
        offset += e->rec_len;
    }

    deallocate_node(found_inode);
    return 0;
}
/* ---------- internal helpers (add near top of ext2.c) ---------- */

static void sync_superblock(void) {
    struct BlockBuffer buf;
    memset(buf.buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, &superblock, sizeof(struct EXT2Superblock));
    write_blocks(&buf, 1, 1);
}

static void sync_bgd_table(void) {
    struct BlockBuffer buf;
    memset(buf.buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, &bgd_table, sizeof(struct EXT2BlockGroupDescriptorTable));
    write_blocks(&buf, 2, 1);
}

static uint32_t alloc_single_block(uint32_t preferred_bgd) {
    for (uint32_t tries = 0; tries < GROUPS_COUNT; tries++) {
        uint32_t g = (preferred_bgd + tries) % GROUPS_COUNT;
        if (bgd_table.table[g].bg_free_blocks_count == 0) continue;

        struct BlockBuffer bm;
        read_blocks(&bm, bgd_table.table[g].bg_block_bitmap, 1);

        for (uint32_t i = 0; i < BLOCKS_PER_GROUP; i++) {
            uint8_t mask = (uint8_t)(1u << (i % 8));
            if ((bm.buf[i / 8] & mask) == 0) {
                bm.buf[i / 8] |= mask;
                write_blocks(&bm, bgd_table.table[g].bg_block_bitmap, 1);

                bgd_table.table[g].bg_free_blocks_count--;
                superblock.s_free_blocks_count--;
                sync_superblock();
                sync_bgd_table();

                return g * BLOCKS_PER_GROUP + i;
            }
        }
    }
    return 0; /* out of space */
}

/* ---------- 1. sync_node ---------- */
void sync_node(struct EXT2Inode *node, uint32_t inode) {
    if (node == NULL || inode == 0) return;

    uint32_t g     = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);

    uint32_t block_no = bgd_table.table[g].bg_inode_table
                      + (local / INODES_PER_TABLE);
    uint32_t offset   = (local % INODES_PER_TABLE) * INODE_SIZE;

    struct BlockBuffer buf;
    read_blocks(&buf, block_no, 1);
    memcpy(buf.buf + offset, node, INODE_SIZE);
    write_blocks(&buf, block_no, 1);
}

/* ---------- 2. allocate_node ---------- */
uint32_t allocate_node(void) {
    for (uint32_t g = 0; g < GROUPS_COUNT; g++) {
        if (bgd_table.table[g].bg_free_inodes_count == 0) continue;

        struct BlockBuffer bm;
        read_blocks(&bm, bgd_table.table[g].bg_inode_bitmap, 1);

        for (uint32_t i = 0; i < INODES_PER_GROUP; i++) {
            uint8_t mask = (uint8_t)(1u << (i % 8));
            if ((bm.buf[i / 8] & mask) == 0) {
                bm.buf[i / 8] |= mask;
                write_blocks(&bm, bgd_table.table[g].bg_inode_bitmap, 1);

                bgd_table.table[g].bg_free_inodes_count--;
                superblock.s_free_inodes_count--;
                sync_superblock();
                sync_bgd_table();

                return g * INODES_PER_GROUP + i + 1;
            }
        }
    }
    return 0;
}

/* ---------- 3. allocate_node_blocks ---------- */
void allocate_node_blocks(void *ptr, struct EXT2Inode *node, uint32_t prefered_bgd) {
    if (ptr == NULL || node == NULL) return;

    uint32_t needed = (node->i_size + BLOCK_SIZE - 1) / BLOCK_SIZE;
    memset(node->i_block, 0, sizeof(node->i_block));
    if (needed == 0) {
        node->i_blocks = 0;
        return;
    }

    uint32_t data_blocks_written = 0;
    uint32_t remaining_bytes = node->i_size;
    uint32_t data_index = 0;

    /* helper lambda-like block: write one data block */
    #define WRITE_DATA_BLK(dst_blk) do {                                  \
        struct BlockBuffer db;                                            \
        memset(db.buf, 0, BLOCK_SIZE);                                    \
        uint32_t chunk = remaining_bytes < BLOCK_SIZE                    \
                       ? remaining_bytes : BLOCK_SIZE;                    \
        memcpy(db.buf, (uint8_t *)ptr + (data_index * BLOCK_SIZE), chunk);\
        write_blocks(&db, (dst_blk), 1);                                  \
        remaining_bytes -= chunk;                                         \
        data_index++;                                                     \
        data_blocks_written++;                                            \
    } while (0)

    uint32_t rem = needed;

    /* Direct */
    for (uint32_t i = 0; i < 12 && rem > 0; i++) {
        uint32_t blk = alloc_single_block(prefered_bgd);
        node->i_block[i] = blk;
        WRITE_DATA_BLK(blk);
        rem--;
    }

    /* Single indirect */
    if (rem > 0) {
        uint32_t ind_blk = alloc_single_block(prefered_bgd);
        node->i_block[12] = ind_blk;

        struct BlockBuffer ind;
        memset(ind.buf, 0, BLOCK_SIZE);
        uint32_t *ind_ptrs = (uint32_t *)ind.buf;

        for (uint32_t j = 0; j < (BLOCK_SIZE / 4) && rem > 0; j++) {
            uint32_t blk = alloc_single_block(prefered_bgd);
            ind_ptrs[j] = blk;
            WRITE_DATA_BLK(blk);
            rem--;
        }
        write_blocks(&ind, ind_blk, 1);
    }

    /* Double indirect */
    if (rem > 0) {
        uint32_t dind_blk = alloc_single_block(prefered_bgd);
        node->i_block[13] = dind_blk;

        struct BlockBuffer dind;
        memset(dind.buf, 0, BLOCK_SIZE);
        uint32_t *dind_ptrs = (uint32_t *)dind.buf;

        for (uint32_t k = 0; k < (BLOCK_SIZE / 4) && rem > 0; k++) {
            uint32_t ind_blk = alloc_single_block(prefered_bgd);
            dind_ptrs[k] = ind_blk;

            struct BlockBuffer ind;
            memset(ind.buf, 0, BLOCK_SIZE);
            uint32_t *ind_ptrs = (uint32_t *)ind.buf;

            for (uint32_t j = 0; j < (BLOCK_SIZE / 4) && rem > 0; j++) {
                uint32_t blk = alloc_single_block(prefered_bgd);
                ind_ptrs[j] = blk;
                WRITE_DATA_BLK(blk);
                rem--;
            }
            write_blocks(&ind, ind_blk, 1);
        }
        write_blocks(&dind, dind_blk, 1);
    }

    #undef WRITE_DATA_BLK

    node->i_blocks = data_blocks_written;
}

/* ---------- 4. deallocate_block ---------- */
uint32_t deallocate_block(uint32_t *locations, uint32_t blocks,
                          struct BlockBuffer *bitmap, uint32_t depth,
                          uint32_t *last_bgd, bool bgd_loaded) {
    for (uint32_t i = 0; i < blocks; i++) {
        uint32_t blk = locations[i];
        if (blk == 0) continue;

        if (depth > 0) {
            struct BlockBuffer ind;
            read_blocks(&ind, blk, 1);
            deallocate_block((uint32_t *)ind.buf, BLOCK_SIZE / 4,
                             bitmap, depth - 1, last_bgd, bgd_loaded);
        }

        uint32_t g   = blk / BLOCKS_PER_GROUP;
        uint32_t bit = blk % BLOCKS_PER_GROUP;

        if (!bgd_loaded || g != *last_bgd) {
            if (bgd_loaded) {
                write_blocks(bitmap, bgd_table.table[*last_bgd].bg_block_bitmap, 1);
            }
            read_blocks(bitmap, bgd_table.table[g].bg_block_bitmap, 1);
            *last_bgd  = g;
            bgd_loaded = true;
        }

        bitmap->buf[bit / 8] &= (uint8_t)~(1u << (bit % 8));
        bgd_table.table[g].bg_free_blocks_count++;
        superblock.s_free_blocks_count++;
    }

    if (bgd_loaded && bitmap != NULL) {
        write_blocks(bitmap, bgd_table.table[*last_bgd].bg_block_bitmap, 1);
    }
    return *last_bgd;
}

/* ---------- 5. deallocate_blocks ---------- */
void deallocate_blocks(void *loc, uint32_t blocks) {
    if (loc == NULL || blocks == 0) return;

    uint32_t *i_block = (uint32_t *)loc;
    struct BlockBuffer bm;
    uint32_t last_g = 0;
    bool loaded = false;
    uint32_t rem = blocks;

    /* Direct */
    uint32_t direct = rem < 12 ? rem : 12;
    if (direct > 0) {
        deallocate_block(i_block, direct, &bm, 0, &last_g, loaded);
        loaded = true;
        rem -= direct;
    }

    /* Single indirect */
    if (rem > 0 && i_block[12] != 0) {
        struct BlockBuffer ind;
        read_blocks(&ind, i_block[12], 1);
        uint32_t to_free = rem < (BLOCK_SIZE / 4) ? rem : (BLOCK_SIZE / 4);
        deallocate_block((uint32_t *)ind.buf, to_free, &bm, 0, &last_g, loaded);
        loaded = true;
        deallocate_block(&i_block[12], 1, &bm, 0, &last_g, true);
        rem -= to_free;
    }

    /* Double indirect */
    if (rem > 0 && i_block[13] != 0) {
        struct BlockBuffer dind;
        read_blocks(&dind, i_block[13], 1);
        uint32_t *dind_ptrs = (uint32_t *)dind.buf;

        for (uint32_t k = 0; k < (BLOCK_SIZE / 4) && rem > 0; k++) {
            uint32_t ind_blk = dind_ptrs[k];
            if (ind_blk == 0) continue;

            struct BlockBuffer ind;
            read_blocks(&ind, ind_blk, 1);

            uint32_t to_free = rem < (BLOCK_SIZE / 4) ? rem : (BLOCK_SIZE / 4);
            deallocate_block((uint32_t *)ind.buf, to_free, &bm, 0, &last_g, loaded);
            loaded = true;
            deallocate_block(&ind_blk, 1, &bm, 0, &last_g, true);
            rem -= to_free;
        }
        deallocate_block(&i_block[13], 1, &bm, 0, &last_g, true);
    }

    sync_superblock();
    sync_bgd_table();
}

/* ---------- 6. deallocate_node ---------- */
void deallocate_node(uint32_t inode) {
    if (inode == 0) return;

    struct EXT2Inode node;
    if (!read_inode(inode, &node)) return;

    if (node.i_blocks > 0) {
        deallocate_blocks(node.i_block, node.i_blocks);
    }

    uint32_t g     = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);

    /* Clear inode bitmap bit */
    struct BlockBuffer ibm;
    read_blocks(&ibm, bgd_table.table[g].bg_inode_bitmap, 1);
    ibm.buf[local / 8] &= (uint8_t)~(1u << (local % 8));
    write_blocks(&ibm, bgd_table.table[g].bg_inode_bitmap, 1);

    bgd_table.table[g].bg_free_inodes_count++;
    superblock.s_free_inodes_count++;
    if (node.i_mode & EXT2_S_IFDIR) {
        if (bgd_table.table[g].bg_used_dirs_count > 0) {
            bgd_table.table[g].bg_used_dirs_count--;
        }
    }

    /* Zero out the inode slot on disk */
    uint32_t block_no = bgd_table.table[g].bg_inode_table
                      + (local / INODES_PER_TABLE);
    uint32_t offset   = (local % INODES_PER_TABLE) * INODE_SIZE;
    struct BlockBuffer buf;
    read_blocks(&buf, block_no, 1);
    memset(buf.buf + offset, 0, INODE_SIZE);
    write_blocks(&buf, block_no, 1);

    sync_superblock();
    sync_bgd_table();
}