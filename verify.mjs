import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

const file = new URL('index.html',import.meta.url);
const html = readFileSync(file,'utf8');
const runtime = html.match(/<script>\s*([\s\S]*?)<\/script>/)[1];
const browser = {
    atob, performance, setTimeout, clearTimeout, TextDecoder, TextEncoder,
    console, WebAssembly, URL, window:{}, document:{currentScript:{src:file.href}},
};
const createBeacon = runInNewContext(runtime+'\ncreateBeacon;',browser);
const blobs = new Map();

async function start(seed=42,storage=blobs) {
    const board = await createBeacon({
        simStorageGet:key=>storage.get(key),
        simStorageSet:(key,value)=>storage.set(key,value),
    });
    board._sim_init(seed);
    const state = () => JSON.parse(board.UTF8ToString(board._sim_state()));
    const advance = ms => {
        for (let t=0;t<ms;t+=20) board._sim_tick(Math.min(20,ms-t));
    };
    const tap = (x,y) => {
        board._sim_touch(1,x,y);
        board._sim_touch(0,x,y);
        advance(20);
    };
    const page = id => assert.equal(state().page,id);
    const pass = id => {
        page(id);
        visited.add(id);
    };
    return {board,state,advance,tap,page,pass};
}
const visited = new Set();
const {board,state,advance,tap,page,pass} = await start();
board._sim_options(0,1,0);
advance(20);
pass(0);
assert.ok(state().hr>=66&&state().hr<=83, JSON.stringify(state()));
assert.ok(state().spo2>=95&&state().spo2<=100,JSON.stringify(state()));
assert.ok(state().ir>42000&&state().ir<49000);
assert.ok(state().acc>.98&&state().acc<1.02);
advance(1500);
assert.ok(state().tx>=1);
assert.equal(state().lastRssiByte,128);
let accepted=false;
for(let i=0;i<70&&!accepted;++i){accepted=!!board._sim_event(0);if(!accepted)advance(20);}
assert.ok(accepted);
advance(20);
assert.equal(state().radio,'CQ WAIT');
tap(100,201);
pass(21);
tap(172,249);
tap(24,21);
page(0);
tap(24,21);
pass(22);
tap(50,60);
page(21);
tap(22,20);
page(22);
tap(24,21);
advance(2190);
assert.equal(state().reply,0);
for(let i=0;i<35&&!state().reply;++i)advance(20);
assert.equal(state().reply,1);
assert.equal(state().lastType,2);
assert.ok(state().cqRssi<=-67&&state().cqRssi>=-91);
assert.equal(state().lastRssiByte,state().cqRssi&255);
advance(3500);
assert.ok(board._sim_event(3));
advance(290);
assert.equal(state().falls,1);
assert.equal(state().alert,1);
board._sim_key(1);
advance(60);
assert.equal(state().alert,0);

tap(65,250);
pass(1);
for(const [x,y,id] of [[61,70,2],[170,70,3],[61,126,4],[170,126,5],
    [61,178,6],[170,178,7],[61,228,8],[170,228,9]]) {
    tap(x,y);
    pass(id);
    tap(22,20);
    page(1);
}
board._sim_scroll(1000);
advance(40);
for(const [x,id] of [[61,10],[170,11],[61,12]]) {
    // Coordinates depend on the firmware's current FUNC scroll limit.
    const maxOffset = 86;
    const idx = id-2;
    tap(x,55+52*Math.floor(idx/2)+20-maxOffset);
    pass(id);
    if(id===10) {tap(50,247);advance(1250);tap(45,246);}
    if(id===11) {tap(77,232);tap(205,232);tap(18,232);tap(204,256);}
    if(id===12) {tap(101,241);advance(500);board._sim_key(0);advance(900);}
    tap(22,20);
}
board._sim_scroll(-1000);
advance(40);
tap(174,230);
page(9);
for(const [x,y,id] of [[61,70,13],[170,70,14],[61,126,15],[170,126,16],[61,178,17]]) {
    tap(x,y);
    pass(id);
    if(id===13) {
        const original=board._sim_panel_mode();
        tap(48,150);
        assert.equal(board._sim_panel_mode(),original^1);
        tap(48,150);
    }
    if(id===14) tap(100,145);
    if(id===15) {tap(90,246);board._sim_key(0);board._sim_key(1);}
    if(id===16) tap(90,245);
    if(id===17) {
        tap(65,248);
        for(const point of [[25,75],[214,75],[25,242],[214,242],[120,153],
            [120,91],[61,186],[183,215]]) tap(...point);
        tap(65,248);
        assert.ok(blobs.get('touch_v1'));
    }
    tap(22,20);
    page(9);
}
tap(22,20);
tap(22,20);
tap(175,250);
pass(18);
tap(120,250);
pass(19);
board._sim_scroll(1000);
advance(20);
tap(100,256);
pass(20);
tap(49,222);
tap(48,127);
tap(194,127);
tap(171,257);
page(19);
assert.ok(blobs.get('settings_v1'));

board._sim_options(0,0,0);
advance(80);
assert.equal(state().hr,-1);
assert.equal(state().spo2,-1);
assert.ok(state().ir<8000);
board._sim_options(0,1,0);
advance(18000);
assert.ok(state().hr>0&&state().spo2>0,JSON.stringify(state()));
assert.equal(visited.size,23);
const restarted=await start();
restarted.board._sim_options(0,1,0);
restarted.advance(1000);
assert.match(restarted.state().txText,/13 dBm/);

const first=await start(1729,new Map());
const second=await start(1729,new Map());
first.advance(120000);
second.advance(120000);
assert.deepEqual(first.state(),second.state());
assert.ok(first.state().rx>=8 && first.state().falls>=1,JSON.stringify(first.state()));
console.log('PASS 23 interactive pages, valid PPG and contact loss, seeded RX/fall, TX reply RSSI, settings and calibration persistence');
