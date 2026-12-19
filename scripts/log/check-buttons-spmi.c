#include "AmethystSpmiRead.h"
#include "AmethystButtons.h"
#include <assert.h>
static unsigned writes,waits,mode;
static uint32_t rd(void *p,unsigned o){(void)p;assert(o==3*32+8 || o==3*32+24);return o==3*32+24?0x51:mode;}
static void wr(void *p,unsigned o,uint32_t v){(void)p;assert(o==3*32 && v==((1u<<27)|(5u<<4)));++writes;}
static void wait(void *p){(void)p;++waits;}
int main(void){
 uint8_t v=0xaa;uint32_t s=0;
 mode=1;assert(!amethyst_spmi_read8(0,rd,wr,wait,3,5,&v,&s) && v==0x51);
 mode=5;v=0xaa;assert(amethyst_spmi_read8(0,rd,wr,wait,3,5,&v,&s)==-5 && v==0xaa);
 mode=0;assert(amethyst_spmi_read8(0,rd,wr,wait,3,5,&v,&s)==-110 && waits==1000 && v==0xaa);
 assert(amethyst_spmi_read8(0,rd,wr,wait,1024,5,&v,&s)==-22 && writes==3);
 // H1b: the shared lock. Released after every outcome above, so a held lock now is someone else's: busy -> -16, no command, the bound.
 assert(amethyst_spmi_busy==0);
 amethyst_spmi_busy=1;waits=0;mode=1;v=0xaa;
 assert(amethyst_spmi_read8(0,rd,wr,wait,3,5,&v,&s)==-16 && writes==3 && waits==AMETHYST_SPMI_LOCK_POLLS && v==0xaa && s==0);
 amethyst_spmi_busy=0;
 assert(!amethyst_spmi_read8(0,rd,wr,wait,3,5,&v,&s) && v==0x51 && writes==4 && amethyst_spmi_busy==0);
 mode=9;assert(amethyst_spmi_read8(0,rd,wr,wait,3,5,&v,&s)==-5 && s==9 && amethyst_spmi_busy==0);
 mode=0;assert(amethyst_spmi_read8(0,rd,wr,wait,3,5,&v,&s)==-110 && amethyst_spmi_busy==0);
 // H1b: the button error policy. Dropped (0x09) and busy keep polling; denied (0x05) stops; 100 in a row stops; a good read resets.
 struct AmethystButtonsErrors e={0,0};
 assert(!amethyst_buttons_error(&e,-5,9) && !amethyst_buttons_error(&e,-16,0) && !amethyst_buttons_error(&e,-110,0) && e.total==3 && e.run==3);
 assert(!amethyst_buttons_error(&e,0,0) && e.run==0 && e.total==3);
 for(unsigned i=1;i<AMETHYST_BUTTONS_ERROR_RUN;++i)assert(!amethyst_buttons_error(&e,-5,9));
 assert(amethyst_buttons_error(&e,-5,9) && e.run==AMETHYST_BUTTONS_ERROR_RUN);
 e.run=0;assert(amethyst_buttons_error(&e,-5,5));
 // the filter: a stop releases held keys
 struct AmethystButtonsFilter f={0,0};uint8_t r=0;
 assert(!amethyst_buttons_step(&f,1,amethyst_buttons_mask(0x90,1),&r) && amethyst_buttons_step(&f,1,amethyst_buttons_mask(0x90,1),&r) && r==2);
 assert(amethyst_buttons_step(&f,0,0,&r) && r==0);
 return 0;
}
