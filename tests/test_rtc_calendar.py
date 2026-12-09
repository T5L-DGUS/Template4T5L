"""Execute both RTC drivers with byte-accurate simulated I2C/VP IO."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class RtcCalendarTest(unittest.TestCase):
    def run_driver(self, driver):
        compiler = os.environ.get('HOST_CC') or shutil.which('clang') or shutil.which('gcc')
        local = Path('D:/youngwork/tools/llvm-mingw-20250709-ucrt-x86_64/bin/clang.exe')
        if not compiler and local.exists():
            compiler = str(local)
        if not compiler:
            self.skipTest('Set HOST_CC to a native clang/gcc compiler')
        source = (ROOT / 'modules/rtc.c').read_text(encoding='utf-8')
        source = source.replace('#include "rtc.h"', '#define ' + driver + '\n' + '''
#include <stdint.h>
#define GPIO_BYTE_SET_OUT(a,b) ((void)0)
#define i2cGPIO_SFR_PORTMDOUT 0
#define i2cSDA_GPIO_PIN 0
#define i2cSCL_GPIO_PIN 1
#ifdef rtcRX_8130
#define TIME_BASE 0x10
#define HOUR_MODE 0
#define WEEK_VALUE(w) (1U << (w))
#else
#define TIME_BASE 0
#define HOUR_MODE 0x80
#define WEEK_VALUE(w) (w)
#endif
static uint8_t chip[256], vpbytes[512];
static unsigned time_writes;
void I2cWriteSingleByte(uint8_t a,uint8_t v) {chip[a]=v;}
uint8_t I2cReadSingleByte(uint8_t a) {return chip[a];}
void I2cWriteMultipleBytes(uint8_t a,uint8_t *p,uint8_t n) {
 if(a==TIME_BASE && n==7)time_writes++;
 while(n--)chip[a++]=*p++;
}
void I2cReadMultipleBytes(uint8_t a,uint8_t *p,uint8_t n) {while(n--)*p++=chip[a++];}
void write_dgus_vp(uint16_t a,uint8_t *p,uint16_t n) {a*=2;n*=2;while(n--)vpbytes[a++]=*p++;}
void read_dgus_vp(uint16_t a,uint8_t *p,uint8_t n) {a*=2;n*=2;while(n--)*p++=vpbytes[a++];}
''')
        source += '''
#include <stdio.h>
#define CHECK(c) do { if(!(c)) {fprintf(stderr,"line %d: %s\\n",__LINE__,#c);return 1;} } while(0)
int main(void) {
 uint8_t t[8]={26,10,27,255,23,59,58,0};
 unsigned y,m,d,n=0,days,i,before; uint8_t week=6;
 static const uint8_t expected[]={26,10,27,2,23,59,58,0};
 static const uint8_t input[]={28,2,29,1,2,3};
 static const uint8_t updated[]={28,2,29,2,1,2,3,0};
 static const uint8_t initial[]={20,1,1,3,0,0,0,0};
 static const uint8_t mdays[]={31,28,31,30,31,30,31,31,30,31,30,31};
 /* 2000-01-01 was Saturday. Check every supported date without using Zeller. */
 for(y=0;y<100;y++)for(m=1;m<=12;m++) {
  days=mdays[m-1]+(m==2 && y%4==0);
  for(d=1;d<=days;d++) {
   t[0]=y;t[1]=m;t[2]=d;CHECK(RtcCalcWeek(t)==week);week=(week+1)%7;n++;
  }
 }
 CHECK(n==36525);
 t[0]=26;t[1]=10;t[2]=27;RtcSetTime(t);
 CHECK(chip[TIME_BASE]==0x58 && chip[TIME_BASE+1]==0x59 && chip[TIME_BASE+2]==(HOUR_MODE|0x23));
 CHECK(chip[TIME_BASE+3]==WEEK_VALUE(2) && chip[TIME_BASE+4]==0x27 && chip[TIME_BASE+5]==0x10 && chip[TIME_BASE+6]==0x26);
 CHECK(t[0]==26 && t[3]==255 && t[4]==23 && t[6]==58);
 RtcReadTime();CHECK(memcmp(vpbytes+0x20,expected,8)==0);
 chip[TIME_BASE+3]=0;RtcReadTime();CHECK(vpbytes[0x23]==2);
 chip[TIME_BASE+3]=0x7f;RtcReadTime();CHECK(vpbytes[0x23]==2);
 /* Every chip weekday encoding must round-trip to Sunday=0 ... Saturday=6. */
 t[1]=12;
 for(i=0;i<7;i++) {
  t[2]=6+i;RtcSetTime(t);CHECK(chip[TIME_BASE+3]==WEEK_VALUE(i));
  RtcReadTime();CHECK(vpbytes[0x23]==i);
 }
 /* One task consumes a decimal VP command and immediately displays the new time. */
 memset(vpbytes+0x20,0xcc,8);
 vpbytes[0x138]=0x5a;vpbytes[0x139]=0xa5;
 memcpy(vpbytes+0x13a,input,6);before=time_writes;
 RtcTask();CHECK(vpbytes[0x138]==0 && vpbytes[0x139]==0);
 CHECK(time_writes==before+1 && memcmp(vpbytes+0x20,updated,8)==0);
 CHECK(chip[TIME_BASE]==3 && chip[TIME_BASE+2]==(HOUR_MODE|1) && chip[TIME_BASE+3]==WEEK_VALUE(2));
 CHECK(chip[TIME_BASE+4]==0x29 && chip[TIME_BASE+6]==0x28);
 RtcTask();CHECK(time_writes==before+1);
 /* An RTC reset gets a real calendar date; a retained clock is left untouched. */
#ifdef rtcRX_8130
 chip[0x1d]=2;
#else
 chip[0x0f]=1;
#endif
 RtcInit();RtcReadTime();CHECK(memcmp(vpbytes+0x20,initial,8)==0);
 CHECK(chip[TIME_BASE+3]==WEEK_VALUE(3));
 before=time_writes;RtcInit();CHECK(time_writes==before);
 return 0;
}
'''
        with tempfile.TemporaryDirectory(prefix='rtc-check-') as folder:
            cfile = Path(folder) / 'rtc_test.c'
            executable = Path(folder) / ('rtc_test.exe' if os.name == 'nt' else 'rtc_test')
            cfile.write_text(source, encoding='utf-8')
            built = subprocess.run([compiler, '-std=c99', '-Wall', '-Wextra', '-Werror',
                                    str(cfile), '-o', str(executable)], capture_output=True, text=True,
                                   encoding='utf-8', errors='replace')
            self.assertEqual(built.returncode, 0, built.stdout + built.stderr)
            env = dict(os.environ)
            env['PATH'] = str(Path(compiler).resolve().parent) + os.pathsep + env.get('PATH', '')
            ran = subprocess.run([str(executable)], capture_output=True, text=True,
                                 encoding='utf-8', errors='replace', env=env)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)

    def test_weekday_bcd_and_setting(self):
        self.run_driver('rtcRX_8130')

    def test_sd2058_decimal_inputs_and_24_hour_setting(self):
        self.run_driver('rtcSD_2058')


if __name__ == '__main__':
    unittest.main()
