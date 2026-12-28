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

bool is_empty_storage(void){
    struct BlockBuffer boot_sector;
    read_blocks(&boot_sector, BOOT_SECTOR, 1);
    return memcmp(boot_sector.buf,fs_signature, sizeof(fs_signature)) != 0;
}

void create_ext2(void){
    struct BlockBuffer buf;
    
    // Write to memory
    memcpy(&buf,fs_signature,sizeof(fs_signature));
    write_blocks(&buf,BOOT_SECTOR,1);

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
}
