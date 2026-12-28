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