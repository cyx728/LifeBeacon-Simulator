#include <emscripten.h>
#include "ui.c"
#include "sensors.c"
#include "nvs.h"

enum { LOG_LINES=120, LOG_WIDTH=27, TX_LOG_CAP=180 };
static snapshot_t sim_snapshot;
static ui_clock_t ui_clock;
static uint16_t pixels[LCD_H*LCD_W];
static uint32_t time_ms, sample_due, motion_due, noise_seed, event_seed;
static bool touch_down, touch_changed, random_on=true, finger=true, walking;
static bool pending, transmitting;
static point_t raw_contact;
static uint32_t fall_at, next_packet, next_fall, next_beacon, reply_at, tx_until, period;
static uint8_t sequence, reply_sequence, peer_sequences[3];
static int cq_strength;
static fall_detector_t detector;
static float pulse_phase, optical_time, optical_noise, movement, motion_mean=1.f;
static unsigned frames, fall_count;
static packet_t received[INBOX_CAPACITY], last_sent;
static char log_rows[LOG_LINES][LOG_WIDTH], tx_summary[TX_LOG_CAP];
static unsigned received_next, received_count, log_next, log_size;

EM_JS(int, read_blob, (const char *name, void *data, int size), {
    const value = Module.simStorageGet(UTF8ToString(name));
    if (!value || value.length !== size * 2 || /[^a-f0-9]/.test(value)) return 1;
    for (let i=0;i<size;++i) HEAPU8[data+i]=parseInt(value.slice(i*2,i*2+2),16);
    return 0;
});
EM_JS(void, write_blob, (const char *name, const void *data, int size), {
    const value = Array.from(HEAPU8.subarray(data,data+size), n=>n.toString(16).padStart(2,'0')).join("");
    Module.simStorageSet(UTF8ToString(name),value);
});
int nvs_get_blob(nvs_handle_t h,const char *name,void *data,size_t *size)
{ (void)h; return read_blob(name,data,*size); }
int nvs_set_blob(nvs_handle_t h,const char *name,const void *data,size_t size)
{ (void)h; write_blob(name,data,size); return ESP_OK; }

uint32_t now_ms(void){return time_ms;}
int64_t esp_timer_get_time(void){return time_ms*1000ll;}
bool panel_init(void){return true;}
uint16_t *panel_buffer(void){return pixels;}
bool panel_flush(void){++frames;return true;}
bool panel_region(int x,int y,int w,int h)
{ (void)x;(void)y;(void)w;(void)h;return panel_flush(); }
void panel_colors(bool mode_bgr,bool mode_invert,bool lsb)
{ (void)mode_bgr;(void)mode_invert;(void)lsb; }
bool key_level(int key){(void)key;return false;}
bool touch_pending(void){return touch_changed;}
bool touch_read(int *x,int *y,int *n)
{
    *x=raw_contact.x; *y=raw_contact.y; *n=touch_down;
    touch_changed=false;
    return true;
}
unsigned i2c_scan(void){return 7;}
unsigned inbox_count(void){return received_count;}
unsigned inbox_copy(unsigned start,packet_t *out,unsigned n)
{
    unsigned count=0;
    for(;count<n&&start+count<received_count;++count)
        out[count]=received[(received_next+INBOX_CAPACITY-1-start-count)%INBOX_CAPACITY];
    return count;
}
unsigned log_count(void){return log_size;}
bool log_get(unsigned n,char out[27])
{
    if(n>=log_size) return false;
    memcpy(out,log_rows[(log_next+LOG_LINES-1-n)%LOG_LINES],LOG_WIDTH);
    return true;
}
void log_line(const char *tag,const char *format,...)
{
    char line[256];
    size_t prefix=snprintf(line,sizeof(line),"[%s] ",tag);
    if(prefix>=sizeof(line)) return;
    va_list args;
    va_start(args,format);
    vsnprintf(line+prefix,sizeof(line)-prefix,format,args);
    va_end(args);
    const size_t length=strlen(line);
    for(size_t pos=0;pos<length;pos+=LOG_WIDTH-1){
        snprintf(log_rows[log_next],LOG_WIDTH,"%.*s",LOG_WIDTH-1,line+pos);
        log_next=(log_next+1)%LOG_LINES;
        if(log_size<LOG_LINES) ++log_size;
    }
}
void clear_fall(void){sim_snapshot.fall=live.fall=false;}
snapshot_t snapshot_read(void){return sim_snapshot;}
const char *radio_label(int state)
{
    static const char *labels[]={"OFFLINE","READY","TX","CQ WAIT","REPLY"};
    return labels[state];
}

static float random_unit(uint32_t *seed)
{
    *seed^=*seed<<13;
    *seed^=*seed>>17;
    *seed^=*seed<<5;
    return (*seed>>8)*0x1p-24f;
}
static float noise(void){return random_unit(&noise_seed)*2.f-1.f;}
static uint32_t interval(uint32_t lowest,uint32_t spread)
{ return lowest+(uint32_t)(random_unit(&event_seed)*spread); }

static void sample_movement(uint32_t at)
{
    const float t=at*.001f;
    const float step=6.2831853f*1.85f*t;
    movement+=.05f*((walking?1.f:0.f)-movement);
    float magnitude=1.f+.003f*sinf(10.4f*t)+.002f*noise();
    magnitude+=movement*(.18f*sinf(step)+.08f*sinf(2.f*step+.5f));
    float roll=.16f+.06f*sinf(.36f*t)+movement*.16f*sinf(step*.5f);
    float pitch=.09f+.04f*cosf(.51f*t)+movement*.14f*cosf(step);
    float turn=0;
    if(fall_at && (int32_t)(at-fall_at)>=0){
        float seconds=(at-fall_at)*.001f;
        if(seconds<.16f) magnitude=.26f+.045f*noise();
        else if(seconds<.24f) magnitude=1.f+2.05f*expf(-350.f*(seconds-.19f)*(seconds-.19f));
        else magnitude=1.f+.16f*expf(-4.f*(seconds-.24f))*sinf(37.f*seconds);
        if(seconds<1.5f){
            roll+=.95f*fminf(seconds*4.f,1.f)*expf(-.9f*seconds);
            turn=190.f*expf(-80.f*(seconds-.17f)*(seconds-.17f));
        }else fall_at=0;
    }
    sim_snapshot.axes[0]=magnitude*sinf(pitch);
    sim_snapshot.axes[1]=magnitude*cosf(pitch)*sinf(roll);
    sim_snapshot.axes[2]=magnitude*cosf(pitch)*cosf(roll);
    sim_snapshot.axes[3]=1.24f*cosf(.36f*t)+movement*10.f*sinf(step)+turn;
    sim_snapshot.axes[4]=-1.17f*sinf(.51f*t)+movement*12.f*cosf(step)-turn*.45f;
    sim_snapshot.axes[5]=.7f*sinf(.9f*t)+movement*4.f*cosf(step)+turn*.3f;
    sim_snapshot.temperature=27.1f+2.2f*(1.f-expf(-t/180.f))+.12f*sinf(t/47.f);
    sim_snapshot.mv=lroundf(fmaxf(3200.f,3990.f-.036f*t+3.f*sinf(t/8.f)-(transmitting?15.f:0.f)));
    sim_snapshot.battery=(int)clip((sim_snapshot.mv-3200)*.1f,0,100);
    motion_mean+=.01f*(magnitude-motion_mean);
    bool was_latched=sim_snapshot.fall;
    fall_update(&detector,at,magnitude,&sim_snapshot.fall);
    if(sim_snapshot.fall&&!was_latched) ++fall_count;
    ++sim_snapshot.mpu_count;
    motion_due+=20;
}

static void sample_optics(float motion)
{
    optical_time+=.01f;
    const float t=optical_time;
    const float bpm=73.f+2.3f*sinf(t*.17f)+.9f*sinf(t*1.25f)+18.f*movement;
    pulse_phase=fmodf(pulse_phase+bpm/6000.f,1.f);
    const float angle=6.2831853f*pulse_phase;
    const float pulse=sinf(angle)+.28f*sinf(2.f*angle-.6f)+.09f*sinf(3.f*angle-.8f);
    const float amplitude=1450.f+155.f*sinf(.24f*t);
    optical_noise=.84f*optical_noise+16.f*noise();
    const float artifact=1250.f*motion*6.f;
    const float ratio=.486f+.025f*sinf(.078f*t);
    const float ir_dc=45200.f+540.f*sinf(.29f*t)+160.f*sinf(.07f*t);
    const float red_dc=39500.f+430.f*sinf(.29f*t+.12f);
    int ir=lroundf(ir_dc+amplitude*pulse+optical_noise+artifact);
    int red=lroundf(red_dc+ratio*(red_dc/ir_dc)*amplitude*pulse+.7f*optical_noise+.9f*artifact);
    if(!finger) { ir=lroundf(6300.f+40.f*noise()); red=lroundf(4800.f+40.f*noise()); }
    sim_snapshot.ir=ir;
    ppg_update(red,ir,motion);
    sim_snapshot.hr=ppg.hr;
    sim_snapshot.spo2=ppg.spo2;
    ++sim_snapshot.sample_count;
}
static int sampled_strength(void)
{ return -67-(int)interval(0,25); }

static const settings_t peers[]={
    {.id=0x2b154fa1,.name="PEER_NORTH"},
    {.id=0x6d19ac24,.name="PEER_EAST"},
    {.id=0xc4320a7c,.name="SEARCH_UNIT"},
};
static bool receive_packet(unsigned type)
{
    if(transmitting) return false;
    unsigned i=type==0?2:interval(0,2);
    if(peers[i].id==cfg.id&&type!=0) i=1-i;
    const int rssi=sampled_strength();
    uint8_t bytes[LB_MAX_FRAME]={'L','B',1};
    size_t length;
    if(type==0){
        for(int b=0;b<4;++b) bytes[3+b]=peers[i].id>>(b*8);
        uint16_t crc=lb_crc(bytes,8);
        bytes[8]=crc; bytes[9]=crc>>8; length=10;
    }else{
        int hr=72+(int)(4.f*sinf(time_ms*.0004f+i))+interval(0,3);
        int spo2=97+interval(0,3);
        length=lb_encode(bytes,&peers[i],type,peer_sequences[i]++,86-i*9,hr,spo2,1,
                         type==2 ? sampled_strength() : -128);
    }
    packet_t packet;
    if(!lb_decode(&packet,bytes,length,rssi)) return false;
    received[received_next]=sim_snapshot.received=packet;
    received_next=(received_next+1)%INBOX_CAPACITY;
    if(received_count<INBOX_CAPACITY) ++received_count;
    ++sim_snapshot.rx_count;
    log_line("rx","%s %08lX %d dBm",packet_label(type),(unsigned long)packet.id,rssi);
    if(type==0&&!pending){
        cq_strength=rssi;
        reply_at=time_ms+cfg.reply_delay;
        pending=true;
        sim_snapshot.radio_state=RADIO_WAIT;
        log_line("response","CQ wait %lu ms",(unsigned long)cfg.reply_delay);
    }
    return true;
}
static bool start_fall(void)
{
    if(fall_at||sim_snapshot.fall||(detector.alerted&&time_ms-detector.last_alert<5000)) return false;
    fall_at=time_ms+1;
    return true;
}
static uint32_t air_time(unsigned length,unsigned sf)
{
    const int divisor=4*(sf-(sf>=11?2:0));
    const int payload=8+5*max(0,(8*(int)length-4*(int)sf+44+divisor-1)/divisor);
    return (uint32_t)ceil((12.25+payload)*(1u<<sf)/125.);
}
static void log_payload(const char *tag,const uint8_t *data,size_t count)
{
    static const char hex[]="0123456789ABCDEF";
    char raw[2*LB_MAX_FRAME+1];
    for(size_t i=0;i<count;++i){
        raw[i*2]=hex[data[i]>>4];
        raw[i*2+1]=hex[data[i]&15];
    }
    raw[count*2]=0;
    log_line(tag,"raw=%s",raw);
}
static void transmit(bool reply)
{
    const int hr=sim_snapshot.hr, spo2=sim_snapshot.spo2;
    const unsigned type=reply?2:1;
    const unsigned level=hr>=0&&spo2>=0?1:0;
    uint8_t bytes[LB_MAX_FRAME];
    size_t count=lb_encode(bytes,&cfg,type,reply?reply_sequence++:sequence++,
                          sim_snapshot.battery,hr,spo2,level,cq_strength);
    lb_decode(&last_sent,bytes,count,0);
    const uint32_t hz=reply?cfg.reply_hz:cfg.hz;
    snprintf(tx_summary,sizeof(tx_summary),"%s · %.3f MHz · SF%u · %u dBm",
             reply?"REPLY":"BEACON",hz/1000000.,cfg.sf,cfg.power);
    pending=false;
    transmitting=true;
    sim_snapshot.radio_state=reply?RADIO_REPLY:RADIO_TX;
    tx_until=time_ms+air_time(count,cfg.sf);
    log_line("tx","%s #%u %lu Hz",packet_label(type),last_sent.seq,(unsigned long)hz);
    log_payload("tx",bytes,count);
}
static void radio_step(void)
{
    if(period!=cfg.period){ period=cfg.period; next_beacon=time_ms+period; }
    if(transmitting){
        if(time_ms<tx_until) return;
        transmitting=false;
        if(last_sent.type==2) ++sim_snapshot.reply_count;
        else ++sim_snapshot.tx_count;
        sim_snapshot.radio_state=RADIO_READY;
        log_line("lora","%s seq=%u",last_sent.type==2?"ResponseTxDone":"TxDone",last_sent.seq);
    }else if(pending && time_ms>=reply_at){
        transmit(true);
    }else if(!pending && time_ms>=next_beacon){
        next_beacon+=period;
        if(next_beacon<=time_ms) next_beacon=time_ms+period;
        transmit(false);
    }
}
EMSCRIPTEN_KEEPALIVE void sim_init(uint32_t seed)
{
    noise_seed=seed^0x6dab1f43u; if(!noise_seed) noise_seed=1;
    event_seed=seed?seed:1;
    time_ms=100;
    config_init();
    cfg=config_running();
    sim_snapshot=(snapshot_t){.max_ok=true,.mpu_ok=true,.touch_ok=true,.battery_ok=true,.radio_ok=true,
        .hr=-1,.spo2=-1,.battery=79,.mv=3990,.radio_state=RADIO_READY,
        .axes={0,0,1,0,0,0},.temperature=27.1f};
    ppg_start();
    for(unsigned second=0;second<16;++second){
        for(unsigned sample=0;sample<100;++sample) sample_optics(.002f);
        live=sim_snapshot; new_history();
    }
    sample_due=motion_due=time_ms;
    next_beacon=time_ms+500;
    period=cfg.period;
    next_packet=time_ms+interval(3500,3500);
    next_fall=time_ms+interval(38000,60000);
    log_line("boot","LifeBeacon HTML");
    log_line("max","100 sps synthetic PPG");
    log_line("mpu","50 sps synthetic IMU");
    log_line("lora","virtual RX ready");
    ui_start(&ui_clock);
    ui_step(&ui_clock);
}
EMSCRIPTEN_KEEPALIVE void sim_tick(unsigned elapsed)
{
    time_ms+=min(elapsed,250);
    cfg=config_running();
    while(sample_due<=time_ms){
        if(motion_due<=sample_due) sample_movement(motion_due);
        float ax=sim_snapshot.axes[0], ay=sim_snapshot.axes[1], az=sim_snapshot.axes[2];
        sample_optics(sqrtf(ax*ax+ay*ay+az*az)-motion_mean);
        sample_due+=10;
    }
    radio_step();
    if(random_on&&time_ms>=next_packet&&!transmitting){
        if(receive_packet(interval(0,3))) next_packet=time_ms+interval(4500,8000);
    }
    if(random_on&&time_ms>=next_fall){
        if(start_fall()||sim_snapshot.fall) next_fall=time_ms+interval(53000,71000);
    }
    ui_step(&ui_clock);
}
EMSCRIPTEN_KEEPALIVE void sim_touch(int down,int x,int y)
{
    raw_contact=(point_t){bound(x,0,239),bound(y,0,279)};
    touch_down=down;
    touch_changed=true;
    inputs(time_ms);
}
EMSCRIPTEN_KEEPALIVE void sim_key(int key)
{
    if(key==0||key==1) short_press(key,time_ms);
}
EMSCRIPTEN_KEEPALIVE void sim_scroll(int change)
{
    if(page==INBOX) inbox_page(change>0?INBOX_ROWS:-INBOX_ROWS);
    else if(page==FUNC||page==TESTS||page==SETTING||page==SETTING_LIST){
        offset=bound(offset+change,0,scroll_limit(page)); redraw();
    }
}
EMSCRIPTEN_KEEPALIVE int sim_event(unsigned type)
{
    if(type<3) return receive_packet(type)?1:0;
    if(type==3) return start_fall()?1:0;
    return 0;
}
EMSCRIPTEN_KEEPALIVE void sim_options(int random_events,int contact,int move)
{
    if(random_events&&!random_on){
        next_packet=time_ms+interval(3500,4500);
        next_fall=time_ms+interval(38000,60000);
    }
    if(finger!=!!contact){
        reset_ppg();
        sim_snapshot.hr=sim_snapshot.spo2=-1;
        log_line("max",contact?"finger contact restored":"finger removed");
    }
    random_on=random_events; finger=contact; walking=move;
}
EMSCRIPTEN_KEEPALIVE const uint16_t *sim_pixels(void){return pixels;}
EMSCRIPTEN_KEEPALIVE unsigned sim_frames(void){return frames;}
EMSCRIPTEN_KEEPALIVE unsigned sim_panel_mode(void){return (bgr?1:0)|(!invert?2:0)|(low_first?4:0);}
EMSCRIPTEN_KEEPALIVE const char *sim_state(void)
{
    static char result[400];
    snprintf(result,sizeof(result),
             "{\"time\":%lu,\"page\":%u,\"hr\":%d,\"spo2\":%d,\"ir\":%d,"
             "\"acc\":%.3f,\"temperature\":%.2f,\"mv\":%d,\"rx\":%lu,\"tx\":%lu,"
             "\"reply\":%lu,\"falls\":%u,\"alert\":%d,\"radio\":\"%s\",\"txText\":\"%s\","
             "\"cqRssi\":%d,\"lastType\":%u,\"lastRssiByte\":%u,\"rawBytes\":%u}",
             (unsigned long)time_ms,page,sim_snapshot.hr,sim_snapshot.spo2,sim_snapshot.ir,
             (double)sqrtf(sim_snapshot.axes[0]*sim_snapshot.axes[0]+sim_snapshot.axes[1]*sim_snapshot.axes[1]+sim_snapshot.axes[2]*sim_snapshot.axes[2]),
             (double)sim_snapshot.temperature,sim_snapshot.mv,(unsigned long)sim_snapshot.rx_count,(unsigned long)sim_snapshot.tx_count,
             (unsigned long)sim_snapshot.reply_count,fall_count,sim_snapshot.fall,radio_label(sim_snapshot.radio_state),tx_summary,
             last_sent.cq_rssi,last_sent.type,last_sent.len?last_sent.raw[last_sent.len-4]:0,last_sent.len);
    return result;
}