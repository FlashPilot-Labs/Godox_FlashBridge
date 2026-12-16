#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned checks;
#define CHECK(x) do { ++checks; assert(x); } while(0)

static void test_usb(void)
{
    uint8_t cfg[] = {
        9,2,41,0,1,1,0,0x80,50,
        9,4,2,0,2,3,0,0,0,
        9,0x21,0x11,1,0,1,0x22,34,0,
        7,5,0x83,3,64,0,1,
        7,5,0x03,3,64,0,2
    };
    hid_pair_t hid;
    CHECK(g3_find_interface(cfg,sizeof(cfg),&hid));
    CHECK(hid.number == 2 && hid.in == 0x83 && hid.out == 3);
    for (size_t i=0; i<sizeof(cfg); i++) CHECK(!g3_find_interface(cfg,i,&hid));
    const uint8_t mutations[][2] = {
        {0,1},{1,4},{2,1},{4,2},{9,0},{12,1},{13,1},{14,8},{15,1},{16,1},
        {18,1},{27,8},{29,0},{30,2},{31,8},{32,1},{33,0},{36,0x82},{40,0}
    };
    for (size_t i = 0; i < sizeof(mutations)/sizeof(mutations[0]); i++) {
        int offset = mutations[i][0];
        uint8_t save = cfg[offset];
        cfg[offset] = mutations[i][1];
        CHECK(!g3_find_interface(cfg,sizeof(cfg),&hid));
        cfg[offset] = save;
    }
    char s[6];
    uint8_t utf16[] = {'X',0,'"',0,'\\',0,1,0,0x23,0x4e,'Y',0};
    fb_printable(s,sizeof(s),utf16,sizeof(utf16)/2,2);
    CHECK(!strcmp(s,"X????"));
}

static void test_reports(void)
{
    char name[G3_MODEL + 1];
    uint8_t p[64];
    const uint8_t expected[64] = {0xaa,0x55,0xa0,[62]=1,[63]=0x9f};
    memset(p,0xa5,sizeof(p));
    g3_query(p);
    CHECK(!memcmp(p,expected,64));
    CHECK(!g3_identity(p,64,name));
    // AA + 55 + A1 + 'X' + '3' + 'S' = 0x27e.
    p[2] = 0xa1;
    memcpy(p+3,"X3S",3);
    p[62] = 2;
    p[63] = 0x7e;
    CHECK(g3_identity(p,64,name));
    CHECK(!strcmp(name,"X3S"));
    for (size_t i=0; i<64; i++) {
        p[i] ^= 1;
        CHECK(!g3_identity(p,64,name) && !name[0]);
        p[i] ^= 1;
        CHECK(!g3_identity(p,i,name));
    }
    CHECK(!g3_identity(p,65,name));
    p[3] = '"';
    p[63] -= 'X' - '"';
    CHECK(!g3_identity(p,64,name));
    memset(p+3,0,57);
    p[62]=1; p[63]=0xa0;
    CHECK(!g3_identity(p,64,name));
    memset(p+3,'A',32);
    p[62]=9; p[63]=0xc0;
    CHECK(g3_identity(p,64,name) && strlen(name)==32);
}

static bool verify_fixture(const uint8_t *data, size_t n, const uint8_t *ref)
{
    const uint8_t abc[16] = {0x90,0x01,0x50,0x98,0x3c,0xd2,0x4f,0xb0,
                             0xd6,0x96,0x3f,0x7d,0x28,0xe1,0x7f,0x72};
    return n == 3 && !memcmp(data,"abc",3) && !memcmp(abc,ref,16);
}

static void test_images(void)
{
    const char *hexes[] = {
        "3cd40ef3f91369d3147c538cf6745f9308d82e14ad94c9bad9c8f129e0753e4d",
        "e9d254a597f5924482bfbbda071dbb6a620eb3c07bc6b18d283c4b0cc7b90650"
    };
    image_t info;
    for (int i=0; i<2; i++) {
        uint8_t hash[32];
        for (unsigned j=0;j<32;j++) {
            unsigned v;
            CHECK(sscanf(hexes[i]+j*2,"%2x",&v)==1);
            hash[j] = (uint8_t)v;
        }
        fb_image_info(&info,1012268,hash);
        CHECK(!strcmp(info.sha256,hexes[i]));
        CHECK(strstr(info.known,i ? "0.38" : "V1.25")!=NULL);
        fb_image_info(&info,1012269,hash);
        CHECK(!info.known[0]);
        hash[0] ^= 1;
        fb_image_info(&info,1012268,hash);
        CHECK(!info.known[0]);
    }
    uint8_t pkg[] = {'a','b','c',0x90,0x01,0x50,0x98,0x3c,0xd2,0x4f,0xb0,
                     0xd6,0x96,0x3f,0x7d,0x28,0xe1,0x7f,0x72,'X','3','S',3,0,
                     0xaa,0x55,0x66,0x99,0x77,0x88,0x22,0x33};
    info.size = sizeof(pkg);
    fb_check_footer(&info,pkg,verify_fixture);
    CHECK(!strcmp(info.footer,"md5") && !strcmp(info.label,"X3S"));
    for (size_t i=0;i<sizeof(pkg);i++) {
        info.size = i;
        fb_check_footer(&info,pkg,verify_fixture);
        CHECK(!info.footer[0] && !info.label[0]);
    }
    info.size = sizeof(pkg);
    pkg[0] ^= 1;
    fb_check_footer(&info,pkg,verify_fixture);
    CHECK(!strcmp(info.footer,"invalid") && !info.label[0]);
    pkg[0] ^= 1;
    pkg[23] = 255;
    fb_check_footer(&info,pkg,verify_fixture);
    CHECK(!strcmp(info.footer,"invalid"));
}

int main(void)
{
    test_usb();
    test_reports();
    test_images();
    printf("%u checks passed\n",checks);
    return 0;
}
