#include "sd_log.h"
#include "pico/stdlib.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Software SPI deliberately preserves the breadboard's nonstandard pinout.
#define CS 25u
#define MOSI 27u
#define MISO 24u
#define SCK 30u
#define BLOCK 512u
#define FAT_EOC 0x0FFFFFFFu
static uint8_t buf[BLOCK];
static uint32_t part_lba, fat_lba, data_lba, root_cluster, cluster_count;
static uint32_t sectors_per_fat, sectors_per_cluster, num_fats;
static uint32_t dir_sector, dir_offset, file_cluster, file_size;
static bool ready;
static const char *error_msg = "not initialized";

const char *sd_log_error(void) { return error_msg; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1]<<8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24); }
static void wr16(uint8_t *p,uint16_t v) { p[0]=v; p[1]=v>>8; }
static void wr32(uint8_t *p,uint32_t v) { p[0]=v; p[1]=v>>8; p[2]=v>>16; p[3]=v>>24; }

static uint8_t xfer(uint8_t b) {
    uint8_t r=0;
    for(int i=7;i>=0;i--) {
        gpio_put(SCK,0);
        gpio_put(MOSI,(b>>i)&1);
        sleep_us(1);
        gpio_put(SCK,1);
        sleep_us(1);
        r=(uint8_t)((r<<1)|gpio_get(MISO));
    }
    gpio_put(SCK,0);
    return r;
}
static void deselect(void) { gpio_put(CS,1); xfer(0xFF); }
static void select_card(void) { gpio_put(CS,0); xfer(0xFF); }
// Caller must deselect after reading response and any trailing bytes.
static uint8_t cmd(uint8_t n,uint32_t arg,uint8_t crc) {
    deselect(); select_card();
    xfer(0x40u|n);
    xfer(arg>>24); xfer(arg>>16); xfer(arg>>8); xfer(arg);
    xfer(crc);
    for(int i=0;i<12;i++) { uint8_t r=xfer(0xFF); if(!(r&0x80))return r; }
    return 0xFF;
}
static bool read_sector(uint32_t lba) {
    if(cmd(17,lba,0x01)!=0) { deselect(); return false; }
    uint8_t token=0xFF;
    for(int i=0;i<20000;i++) { token=xfer(0xFF); if(token!=0xFF)break; }
    if(token!=0xFE) { deselect(); return false; }
    for(unsigned i=0;i<BLOCK;i++)buf[i]=xfer(0xFF);
    xfer(0xFF);xfer(0xFF); // discard CRC
    deselect(); return true;
}
static bool write_sector(uint32_t lba) {
    if(cmd(24,lba,0x01)!=0) { deselect(); return false; }
    xfer(0xFF); xfer(0xFE);
    for(unsigned i=0;i<BLOCK;i++)xfer(buf[i]);
    xfer(0xFF);xfer(0xFF); // dummy CRC, SPI CRC off
    uint8_t response=xfer(0xFF);
    if((response&0x1F)!=0x05) { deselect(); return false; }
    bool finished=false;
    for(int i=0;i<200000;i++) { if(xfer(0xFF)==0xFF) { finished=true; break; } }
    deselect();return finished;
}
static uint32_t cluster_lba(uint32_t cl) {return data_lba+(cl-2u)*sectors_per_cluster;}
static bool fat_get(uint32_t cl,uint32_t *value) {
    if(!read_sector(fat_lba+(cl*4u)/BLOCK))return false;
    *value=rd32(&buf[(cl*4u)%BLOCK])&0x0FFFFFFFu;
    return true;
}
static bool fat_set(uint32_t cl,uint32_t value) {
    uint32_t sector=(cl*4u)/BLOCK;
    uint32_t offset=(cl*4u)%BLOCK;
    for(uint32_t copy=0;copy<num_fats;copy++) {
        uint32_t lba=fat_lba+copy*sectors_per_fat+sector;
        if(!read_sector(lba))return false;
        uint32_t old=rd32(&buf[offset]);
        wr32(&buf[offset],(old&0xF0000000u)|(value&0x0FFFFFFFu));
        if(!write_sector(lba))return false;
    }
    return true;
}
static uint32_t allocate_cluster(void) {
    // Linear scan is adequate for modest session logs, but not optimized.
    for(uint32_t cl=2;cl<cluster_count+2u;cl++) {
        uint32_t val;
        if(!fat_get(cl,&val))return 0;
        if(val==0) {
            if(!fat_set(cl,FAT_EOC))return 0;
            // Clear all sectors before making the cluster visible to a file.
            memset(buf,0,BLOCK);
            for(uint32_t s=0;s<sectors_per_cluster;s++)
                if(!write_sector(cluster_lba(cl)+s))return 0;
            return cl;
        }
    }
    return 0;
}
static bool locate_directory_entry(void) {
    uint32_t cl=root_cluster;
    uint32_t empty_lba=0,empty_off=0;
    const uint8_t name[11]={'S','H','O','T','S',' ',' ',' ','C','S','V'};
    for(uint32_t steps=0;steps<cluster_count;steps++) {
        for(uint32_t s=0;s<sectors_per_cluster;s++) {
            uint32_t lba=cluster_lba(cl)+s;
            if(!read_sector(lba))return false;
            for(uint32_t off=0;off<BLOCK;off+=32) {
                uint8_t *e=&buf[off];
                if(!memcmp(e,name,11) && !(e[11]&0x08)) {
                    dir_sector=lba;dir_offset=off;
                    file_cluster=((uint32_t)rd16(e+20)<<16)|rd16(e+26);
                    file_size=rd32(e+28);return true;
                }
                if((e[0]==0 || e[0]==0xE5) && !empty_lba) {
                    empty_lba=lba;empty_off=off;
                }
                if(e[0]==0)break;
            }
        }
        uint32_t next;
        if(!fat_get(cl,&next))return false;
        if(next>=0x0FFFFFF8u)break;
        if(next<2 || next>=cluster_count+2u)return false;
        cl=next;
    }
    if(!empty_lba) {error_msg="root directory full";return false;}
    dir_sector=empty_lba;dir_offset=empty_off;
    file_cluster=0;file_size=0;
    if(!read_sector(dir_sector))return false;
    uint8_t *e=&buf[dir_offset];
    memset(e,0,32);memcpy(e,name,11);e[11]=0x20;
    return write_sector(dir_sector);
}
static bool update_entry(void) {
    if(!read_sector(dir_sector))return false;
    uint8_t *e=&buf[dir_offset];
    wr16(e+20,(uint16_t)(file_cluster>>16));
    wr16(e+26,(uint16_t)file_cluster);
    wr32(e+28,file_size);
    return write_sector(dir_sector);
}
static bool append_bytes(const uint8_t *data,uint32_t count) {
    // No concurrent access; called only between captures on core 0.
    while(count) {
        uint32_t cluster_bytes=sectors_per_cluster*BLOCK;
        uint32_t cluster_index=file_size/cluster_bytes;
        uint32_t in_cluster=file_size%cluster_bytes;
        uint32_t cl=file_cluster;
        if(!cl) {
            cl=allocate_cluster();if(!cl)return false;
            file_cluster=cl;
            if(!update_entry())return false;
        }
        for(uint32_t i=0;i<cluster_index;i++) {
            uint32_t next;
            if(!fat_get(cl,&next))return false;
            if(next>=0x0FFFFFF8u) {
                next=allocate_cluster();if(!next)return false;
                if(!fat_set(cl,next))return false;
            }
            if(next<2 || next>=cluster_count+2u)return false;
            cl=next;
        }
        uint32_t lba=cluster_lba(cl)+in_cluster/BLOCK;
        uint32_t offset=in_cluster%BLOCK;
        uint32_t n=BLOCK-offset;
        if(n>count)n=count;
        if(!read_sector(lba))return false;
        memcpy(buf+offset,data,n);
        if(!write_sector(lba))return false;
        data+=n;count-=n;file_size+=n;
        if(!update_entry())return false;
    }
    return true;
}
static bool card_init(void) {
    gpio_init(CS);gpio_set_dir(CS,GPIO_OUT);gpio_put(CS,1);
    gpio_init(MOSI);gpio_set_dir(MOSI,GPIO_OUT);gpio_put(MOSI,1);
    gpio_init(SCK);gpio_set_dir(SCK,GPIO_OUT);gpio_put(SCK,0);
    gpio_init(MISO);gpio_set_dir(MISO,GPIO_IN);gpio_pull_up(MISO);
    for(int i=0;i<12;i++)xfer(0xFF);
    bool idle=false;
    for(int i=0;i<100;i++) {
        if(cmd(0,0,0x95)==1)idle=true;
        deselect();if(idle)break;sleep_ms(10);
    }
    if(!idle)return false;
    if(cmd(8,0x1AA,0x87)!=1) {deselect();return false;}
    uint8_t r7[4];for(int i=0;i<4;i++)r7[i]=xfer(0xFF);
    deselect();if(r7[2]!=1 || r7[3]!=0xAA)return false;
    bool initialized=false;
    for(int i=0;i<1000;i++) {
        uint8_t r=cmd(55,0,0x01);deselect();if(r>1)break;
        r=cmd(41,0x40000000,0x01);deselect();
        if(r==0) {initialized=true;break;}
        sleep_ms(1);
    }
    if(!initialized)return false;
    if(cmd(58,0,0x01)!=0) {deselect();return false;}
    uint8_t ocr[4];for(int i=0;i<4;i++)ocr[i]=xfer(0xFF);
    deselect();return (ocr[0]&0xC0u)==0xC0u; // SDHC/SDXC block addressing
}

bool sd_log_init(void) {
    ready=false;error_msg="SD SPI initialization failed";
    if(!card_init())return false;
    error_msg="SD boot sector read failed";
    if(!read_sector(0))return false;
    if(buf[510]!=0x55 || buf[511]!=0xAA) {error_msg="missing boot signature";return false;}
    // Accept a FAT32 superfloppy or MBR with a first FAT32 partition.
    part_lba=0;
    if(!(buf[0]==0xEB || buf[0]==0xE9)) {
        uint8_t type=buf[450];
        if(type!=0x0B && type!=0x0C) {error_msg="requires MBR FAT32 partition";return false;}
        part_lba=rd32(buf+454);
        if(!part_lba) {error_msg="invalid partition";return false;}
        if(!read_sector(part_lba))return false;
    }
    if(buf[510]!=0x55 || buf[511]!=0xAA || rd16(buf+11)!=512 ||
       rd16(buf+17)!=0 || rd16(buf+22)!=0 || buf[16]==0) {
        error_msg="requires FAT32 with 512-byte sectors";return false;
    }
    sectors_per_cluster=buf[13];
    uint32_t reserved=rd16(buf+14);
    num_fats=buf[16];
    sectors_per_fat=rd32(buf+36);
    root_cluster=rd32(buf+44);
    uint32_t total=rd16(buf+19)?rd16(buf+19):rd32(buf+32);
    if(!sectors_per_cluster || (sectors_per_cluster&(sectors_per_cluster-1)) ||
       sectors_per_cluster>128 || !reserved || !sectors_per_fat ||
       num_fats>2 || root_cluster<2 || total<=reserved+num_fats*sectors_per_fat) {
        error_msg="invalid FAT32 parameters";return false;
    }
    fat_lba=part_lba+reserved;
    data_lba=fat_lba+num_fats*sectors_per_fat;
    cluster_count=(total-reserved-num_fats*sectors_per_fat)/sectors_per_cluster;
    if(cluster_count<65525 || root_cluster>=cluster_count+2u) {
        error_msg="not a supported FAT32 volume";return false;
    }
    error_msg="SHOTS.CSV directory lookup failed";
    if(!locate_directory_entry())return false;
    if(file_size && (file_cluster<2 || file_cluster>=cluster_count+2u)) {
        error_msg="invalid SHOTS.CSV cluster";return false;
    }
    ready=true;error_msg="OK";
    if(file_size==0) {
        static const char header[]="shot,duration_ms,peak_speed_dps,peak_accel_g,peak_x_dps,peak_y_dps,peak_z_dps,samples,missing,flex_min,flex_max\r\n";
        if(!append_bytes((const uint8_t*)header,sizeof(header)-1)) {
            ready=false;error_msg="CSV header write failed";return false;
        }
    }
    return true;
}

bool sd_log_append(const shot_view_t *s) {
    if(!ready || !s || s->phase!=SHOT_COMPLETE) return false;
    char line[192];
    int n=snprintf(line,sizeof(line),"%lu,%lu,%.2f,%.3f,%.2f,%.2f,%.2f,%lu,%lu,%u,%u\r\n",
        (unsigned long)s->completed_count,(unsigned long)s->result.duration_ms,
        (double)s->result.peak_speed_dps,(double)s->result.peak_accel_g,
        (double)s->result.peak_axis_dps[0],(double)s->result.peak_axis_dps[1],
        (double)s->result.peak_axis_dps[2],(unsigned long)s->result.sample_count,
        (unsigned long)s->result.missing_samples,s->result.flex_min,s->result.flex_max);
    if(n<=0 || n>=(int)sizeof(line)) {error_msg="CSV line too long";return false;}
    if(!append_bytes((const uint8_t*)line,(uint32_t)n)) {
        ready=false;error_msg="SD write failed; logging disabled";return false;
    }
    return true;
}
