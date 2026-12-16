#include "hotspot.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const fb_ap_t initial = { "Example", "sample-123" };
static fb_ap_t next;

static bool parse(const char *s)
{
    return fb_ap_parse(&next,&initial,(const uint8_t *)s,strlen(s));
}

int main(void)
{
    char escaped[2*FB_SSID_MAX+1];
    assert(fb_ap_valid(&initial));
    assert(parse("中文名字\n"));
    assert(!strcmp(next.name,"中文名字") && !strcmp(initial.password,next.password));
    assert(parse("Example\n1234 678"));
    assert(!strcmp(next.password,"1234 678"));
    assert(parse("A\"B\\\nnot&url="));
    fb_ap_json_name(&next,escaped);
    assert(!strcmp(escaped,"A\\\"B\\\\"));
    assert(!strstr(escaped,"not&url="));
    char input[128];
    memset(input,'"',32); input[32]='\n'; memset(input+33,'Z',63); input[96]=0;
    assert(parse(input));
    assert(strlen(next.name)==32 && strlen(next.password)==63);
    fb_ap_json_name(&next,escaped);
    assert(strlen(escaped)==64 && fb_ap_valid(&next));
    input[96]='Z'; input[97]=0;
    assert(!parse(input));
    const char *invalid[] = {
        "", "\n", "abc", " Name\n", "Name \n", " \n12345678", "Name\n1234567",
        "Name\n12345678\n", "Name\n密码不合规", "abc\x7f\n", "bad\x1f\n", "\xc1\x80\n",
        "\xf4\x90\x80\x80\n", "\xe0\x80\x80\n", "\xed\xa0\x80\n", "\xf0\x80\x80\x80\n",
        "\xf0\x9f\x8c\n", "\xf5\x80\x80\x80\n", "一二三四五六七八九十字\n"
    };
    for(size_t i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i) assert(!parse(invalid[i]));
    assert(!fb_ap_parse(&next,&initial,(const uint8_t *)"a\0b\n",4));
    assert(parse("一二三四五六七八九十AB\n"));
    assert(parse("🌈\nabc12345"));
    assert(!strcmp(next.name,"🌈"));
    memset(next.name,'a',sizeof(next.name)); assert(!fb_ap_valid(&next));
    next=initial;
    memset(next.password,'a',sizeof(next.password)); assert(!fb_ap_valid(&next));
    puts("Wi-Fi settings, UTF-8 boundaries and JSON escaping passed");
}
