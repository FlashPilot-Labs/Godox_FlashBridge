// Host-side independent HID receiver. No ESP-IDF, USB or serial port.
#include "upgrade.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t data[FB_CAPACITY];
static device_t device;
static g3_request_t req;
static g3_progress_t status;
static unsigned sent, received, settled, fail_send, fail_receive, corrupt, late;
static uint8_t previous[64];

static uint32_t read_be(const uint8_t *p)
{
    uint32_t v = 0;
    for (unsigned i = 0; i < 4; ++i) v = 256 * v + p[i];
    return v;
}

static void init(size_t n, bool modern)
{
    device = (device_t){.vid=0x0483,.pid=0x572b,.hid={0,0x81,1},.attempts=2,.connections=7,
                        .state="no_reply",.product="Godox_IAP"};
    req = (g3_request_t){.data=data,.connection=7,.image={.size=n,.body_size=n,.footer=""},
                         .token="123456789abcdef0",.modern=modern};
    if (modern) {
        device.state="identified";
        strcpy(device.identity, "X3S");
        device.reports=1;
        req.image.size += 29;
        req.image.footer="md5";
        strcpy(req.image.label, "X3S");
    }
    status = g3_queued(&req);
    sent=received=settled=fail_send=fail_receive=corrupt=late=0;
    memset(previous,0,sizeof(previous));
}

static uint8_t expected(size_t i)
{
    return i < req.image.body_size ? data[i] : 255;
}

static g3_result_t write_mock(const uint8_t *p)
{
    unsigned pos = sent++;
    if (sent == fail_send) return G3_IO;
    if (pos == 0) {
        assert(!memcmp(p,previous,64) && !received && !settled);
        return G3_OK;
    }
    assert(settled==1);
    if (pos >= 3) {
        unsigned b=(pos-3)/17, r=(pos-3)%17;
        assert(received == b+2 && status.confirmed == b && b < status.total);
        if (r) {
            for (unsigned k = 0; k < 64; ++k)
                assert(p[k] == expected(b*1024+(r-1)*64+k));
            memcpy(previous,p,64);
            return G3_OK;
        }
        unsigned idx=req.modern ? read_be(p+3) : (p[2]/16u)*256u+p[3];
        assert(idx==b);
        if (req.modern) assert(p[2]==8);
        else assert((p[2]&15)==4);
        uint32_t sum=0;
        for (unsigned k=0;k<1024;++k) sum+=expected(b*1024+k);
        assert(read_be(p+(req.modern?7:4))==sum);
        for (unsigned k=req.modern?11:8;k<60;++k) assert(p[k]==previous[k]);
    } else {
        assert(received == pos-1 && p[2] == (pos==1?0:2));
        for(unsigned i=3;i<60;i++) assert(!p[i]);
    }
    assert(p[0]==0xaa && p[1]==0x55);
    unsigned sum=0;
    for(unsigned i=0;i<60;i++) sum+=p[i];
    assert(sum==read_be(p+60));
    return G3_OK;
}

static g3_result_t pause_mock(unsigned ms)
{
    assert(sent==1 && !received && ms==100);
    ++settled;
    return G3_OK;
}

static g3_result_t read_mock(uint8_t *p, unsigned timeout)
{
    ++received;
    assert(timeout==(received==2 ? 60000 : 10000));
    assert(sent==(received<=2 ? received+1 : 3+17*(received-2)));
    if (received==fail_receive) return received==2 ? G3_REMOVED : G3_TIMEOUT;
    memset(p,0,64);
    p[0]=0xaa; p[1]=0x55;
    p[2]=received==late?0xa1:1;
    p[62]=1; p[63]=p[2]-1;
    if(received==corrupt) p[20]^=1;
    return G3_OK;
}

static void progress_mock(const g3_progress_t *p)
{
    assert(p->connection==req.connection && !strcmp(p->token,req.token));
    assert(p->confirmed<=p->total && p->confirmed>=status.confirmed);
    assert(p->confirmed==(received>2 ? received-2-(p->error!=G3_OK && (fail_receive==received||corrupt==received||late==received)) : 0));
    status=*p;
}

static void run(g3_result_t want)
{
    g3_io_t mock={write_mock,pause_mock,read_mock,progress_mock};
    g3_run(&req,&device,&mock);
    assert(!status.active && status.error==want);
    if (want==G3_OK) {
        assert(!strcmp(status.phase,"done") && status.confirmed==status.total);
        assert(sent==3+17*status.total && received==2+status.total);
    } else assert(strcmp(status.phase,"done"));
}

static void simulated(void)
{
    for(unsigned i=64; i<sizeof(data); ++i) data[i]=(uint8_t)(i*31 + i/61);
    const uint8_t vectors[]={0xc0,0x77,4,0x20,0xf9,0x4a,0,8,0x65,0x4b,0,8,0xfd,0x4b,0,8};
    memcpy(data,vectors,sizeof(vectors));
    size_t sizes[]={1024,1025,2047,2048,255*1024,256*1024,256*1024+1,1012268,0xfb800};
    for (unsigned i=0;i<sizeof(sizes)/sizeof(sizes[0]);++i) {
        init(sizes[i],false); run(G3_OK);
        init(sizes[i],true); run(G3_OK);
    }
    init(1024,true); strcpy(device.identity,"XYZ"); strcpy(req.image.label,"XYZ");
    req.image.size=FB_CAPACITY; req.image.body_size=FB_CAPACITY-29; status=g3_queued(&req);
    run(G3_OK);
    for(unsigned i=1;i<=5;i++){
        init(2049,false); fail_receive=i;run(i==2?G3_REMOVED:G3_TIMEOUT);
        assert(received==i);
        init(2049,false); corrupt=i;run(G3_BAD_REPLY);assert(received==i);
        init(2049,true); late=i;run(G3_BAD_REPLY);assert(received==i);
    }
    for(unsigned i=1;i<=3+3*17;i++){
        init(2049,false);fail_send=i;run(G3_IO);assert(sent==i);
    }
    init(1024,false);++device.connections;run(G3_CHANGED);assert(!sent);
    init(1024,false);device.state="io_error";run(G3_CHANGED);assert(!sent);
    init(1024,false);device.reports=1;run(G3_CHANGED);assert(!sent);
    init(1024,false);device.hid.in=0;run(G3_CHANGED);assert(!sent);
    init(1024,false);device.product[0]='X';run(G3_CHANGED);assert(!sent);
    init(1024,false);device.attempts=1;run(G3_CHANGED);assert(!sent);
    init(1024,false);req.image.footer="invalid";run(G3_CHANGED);assert(!sent);
    init(1024,true);req.image.footer="";run(G3_CHANGED);assert(!sent);
    init(1024,true);strcpy(req.image.label,"X3C");run(G3_CHANGED);assert(!sent);
    init(1024,false);req.modern=true;run(G3_CHANGED);assert(!sent);
    init(0xfb801,false);run(G3_CHANGED);assert(!sent);
    init(1023,false);run(G3_CHANGED);assert(!sent);
    init(1024,false);data[4]&=0xfe;run(G3_CHANGED);assert(!sent);
    init(1024,false);memset(data,0xe9,1024);run(G3_CHANGED);assert(!sent);
    puts("Mock transport, guard, boundary and failure cases passed");
}

static bool reject_tagged(const uint8_t *p, size_t n, const uint8_t *digest)
{
    (void)p; (void)n; (void)digest;
    return false;
}

int main(int argc,char **argv)
{
    simulated();
    for(int i=1;i<argc;++i) {
        FILE *f=fopen(argv[i],"rb");
        assert(f);
        size_t n=fread(data,1,sizeof(data),f);
        assert(!ferror(f) && feof(f));
        fclose(f);
        init(n,false);
        fb_check_footer(&req.image,data,reject_tagged); // Raw X3-S samples only
        assert(!req.image.footer[0]);
        run(G3_OK);
        printf("%u bytes, %u blocks, %u OUT reports, %u mock ACKs verified\n",(unsigned)n,status.total,sent,received);
    }
}
