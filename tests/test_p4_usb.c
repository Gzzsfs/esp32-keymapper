// 真實 usbid_prepare + 可重播亂數，輸出每個模擬裝置給 Android 認板測試。
#include "usbid.h"
#include "usb_pairs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned draws, sample;
static void next8(uint8_t *v) {
    ++draws;
    for (int i=0;i<8;++i) v[i]=(uint8_t)(draws*11+i);
    v[0]=sample>>8; v[1]=sample;
}

int main(void) {
    const uint8_t mac[6]={0,17,34,51,68,85};
    const uint8_t digest[12]={0x47,0xb0,0xa6,0x64,0xff,0x14,0xb6,0x1a,0x96,0xd0,0x6a,0xc4};
    usbid_state_t rtc={0};
    unsigned all=ID_BIT(ID_COUNT)-1;
    assert(USB_PAIR_COUNT>=51 && ID_COUNT==6);
    for (unsigned row=0;row<USB_PAIR_COUNT;row++) {
        sample=(row*65536u+32768)/USB_PAIR_COUNT;
        for (unsigned mask=0;mask<=all;mask++) {
            const usb_pair_t *ids=&usb_pairs[(mask & ID_BIT(ID_PAIR)) ? row : 0];
            usbid_profile_t a={0}, b={0};
            unsigned before=draws;
            usbid_prepare(&a,&rtc,mask,true,true,false,mac,next8);
            unsigned spent=!!(mask&ID_BIT(ID_PAIR))+!!(mask&ID_BIT(ID_PRODUCT))+!!(mask&ID_BIT(ID_SERIAL))+
                !!(mask&(ID_BIT(ID_INTERFACE)|ID_BIT(ID_MAKER)|ID_BIT(ID_REVISION)));
            assert(draws==before+spent);
            usbid_prepare(&b,&rtc,mask,false,true,true,mac,next8);
            assert(draws==before+spent && !strcmp(a.serial,b.serial) && !strcmp(a.product,b.product));
            assert(!strcmp(a.labels.maker,b.labels.maker) && !strcmp(a.labels.interface,b.labels.interface)
                    && a.labels.revision==b.labels.revision);
            assert(a.vid==ids->vid && b.vid==ids->vid && a.pid==ids->android && b.pid==ids->ios);
            assert((mask&ID_BIT(ID_SERIAL)) ? strlen(a.serial)==18 : !strcmp(a.serial,"001122334455"));
            assert((mask&ID_BIT(ID_PRODUCT)) ? strlen(a.product)==10 : !strcmp(a.product,"Input Bridge P4"));
            assert((mask&ID_BIT(ID_MAKER)) ? strlen(a.labels.maker)==12 : !strcmp(a.labels.maker,"CHY Lab"));
            assert((mask&ID_BIT(ID_INTERFACE)) ? strlen(a.labels.interface)==11 : !strcmp(a.labels.interface,"Config"));
            assert((mask&ID_BIT(ID_REVISION)) ? (a.labels.revision>=0x121 && a.labels.revision<=0x129) : a.labels.revision==0x120);
            for(int ios=0;ios<2;++ios) {
                uint8_t info[USBID_INFO];
                usbid_info(info,3,ios,!!(mask&ID_BIT(ID_SERIAL)),3,digest);
                printf("%u\t%u\t%s\t%s\t%d\t",a.vid,ios ? b.pid : a.pid,a.product,a.serial,ios);
                for(unsigned i=0;i<sizeof info;i++) printf("%02X",info[i]);
                puts("");
            }
        }
    }
    usbid_profile_t profile={0};
    unsigned before=draws;
    rtc.serial.check ^= 1;
    usbid_prepare(&profile,&rtc,all,false,true,false,mac,next8);
    assert(draws==before+1 && usbid_ok(&rtc.serial));
    usbid_prepare(&profile,&rtc,all,false,false,false,mac,next8);
    assert(strlen(profile.product)==7 && !strncmp(profile.product,"HYA",3));
    assert(usb_pair_mode(0x303a,0x1001)<0 && usb_pair_mode(0x303a,0x4016)<0);
}
