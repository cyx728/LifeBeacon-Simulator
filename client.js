
(async function run() {
    const byId = id => document.getElementById(id);
    const canvas = byId('lcd');
    const context = canvas.getContext('2d', {alpha:false});
    const screenImage = context.createImageData(canvas.width, canvas.height);
    const loading = byId('loading');
    const local = new Map();
    const prefix = 'LifeBeacon.HTML.';
    function useLocalStorage(operation) {
        try {
            return operation(localStorage);
        } catch {
            byId('save-info').textContent = '当前浏览器仅支持在本次打开期间保存设置。';
            return null;
        }
    }

    try {
        const device = await createBeacon({
            simStorageGet(name) {
                return local.get(name) ?? useLocalStorage(storage => storage.getItem(prefix + name));
            },
            simStorageSet(name, value) {
                local.set(name,value);
                useLocalStorage(storage => storage.setItem(prefix + name,value));
            },
        });
        const querySeed = new URLSearchParams(location.search).get('seed');
        const seed = querySeed === null
            ? crypto.getRandomValues(new Uint32Array(1))[0]
            : Number(querySeed) >>> 0;
        device._sim_init(seed);
        useLocalStorage(storage => storage.getItem(prefix + 'settings_v1'));

        let walking = false;
        let frameCount = 0, lastTime, carry = 0, pointer, lastSurvey = -500;
        const digits = new Intl.NumberFormat('zh-CN');
        const controls = document.querySelectorAll('[data-key],[data-motion],[data-event],#random,#contact');
        for (const control of controls) control.disabled = false;
        loading.hidden = true;

        function draw() {
            const n = device._sim_frames();
            if (frameCount === n) return;
            frameCount = n;
            const mode = device._sim_panel_mode();
            const source = device.HEAPU16;
            const start = device._sim_pixels() >>> 1;
            const data = screenImage.data;
            for (let i=0; i<canvas.width*canvas.height; i++) {
                let word = source[start+i];
                word = (word << 8 & 0xff00) | word >>> 8;
                if (mode & 2) word ^= 0xffff;
                let red = word >>> 11, blue = word & 31;
                if (mode & 1) [red,blue] = [blue,red];
                data[i*4] = red*255/31;
                data[i*4+1] = (word >>> 5 & 63)*255/63;
                data[i*4+2] = blue*255/31;
                data[i*4+3] = 255;
            }
            context.putImageData(screenImage,0,0);
        }

        function survey() {
            const state = JSON.parse(device.UTF8ToString(device._sim_state()));
            const reading = {
                hr:state.hr>=0 ? state.hr+' bpm' : '待稳定',
                spo2:state.spo2>=0 ? state.spo2+'%' : '待稳定',
                ir:digits.format(state.ir),
                acc:state.acc.toFixed(2)+' g',
                temperature:state.temperature.toFixed(1)+' °C',
                voltage:(state.mv/1000).toFixed(2)+' V',
                radio:state.radio, rx:state.rx, tx:state.tx, reply:state.reply,
                'last-tx':state.txText || '等待虚拟发射。',
            };
            for (const [name,value] of Object.entries(reading)) {
                const element = byId(name);
                if (element.textContent !== String(value)) element.textContent = value;
            }
        }

        function step(now) {
            carry += lastTime === undefined ? 0 : Math.min(now-lastTime,250);
            lastTime = now;
            device._sim_tick(Math.trunc(carry));
            carry -= Math.trunc(carry);
            draw();
            if (now-lastSurvey >= 200) {
                survey();
                lastSurvey = now;
            }
            requestAnimationFrame(step);
        }
        document.addEventListener('visibilitychange', () => {lastTime = undefined;});
        function point(event) {
            const box = canvas.getBoundingClientRect();
            return [Math.floor((event.clientX-box.left)*240/box.width),
                    Math.floor((event.clientY-box.top)*280/box.height)];
        }
        canvas.addEventListener('pointerdown', event => {
            if (event.button !== 0 || pointer !== undefined) return;
            pointer = event.pointerId;
            canvas.setPointerCapture(pointer);
            device._sim_touch(1,...point(event));
        });
        canvas.addEventListener('pointermove', event => {
            if (pointer === event.pointerId) device._sim_touch(1,...point(event));
        });
        const release = event => {
            if (pointer !== event.pointerId) return;
            pointer = undefined;
            device._sim_touch(0,...point(event));
        };
        for (const type of ['pointerup','pointercancel','lostpointercapture']) canvas.addEventListener(type,release);
        canvas.addEventListener('wheel', event => {
            if (!event.deltaY) return;
            event.preventDefault();
            device._sim_scroll(Math.sign(event.deltaY)*42);
        },{passive:false});
        for (const button of document.querySelectorAll('[data-key]'))
            button.addEventListener('click', () => {device._sim_key(Number(button.dataset.key));});
        window.addEventListener('keydown',event=>{
            if (event.repeat || ['INPUT','TEXTAREA','SELECT'].includes(document.activeElement.tagName)) return;
            if (event.key==='ArrowRight'||event.key==='Escape') {
                event.preventDefault();
                device._sim_key(event.key==='ArrowRight'?0:1);
            }
        });
        function options() {
            device._sim_options(byId('random').checked,byId('contact').checked,walking);
        }
        const modes = document.querySelectorAll('[data-motion]');
        for (const button of modes) button.addEventListener('click',()=>{
            walking = button.dataset.motion==='1';
            for (const mode of modes) mode.setAttribute('aria-pressed',String(mode===button));
            options();
        });
        byId('random').addEventListener('change',options);
        byId('contact').addEventListener('change',options);
        const events = ['已收到短 CQ，将按设定延时应答。','已收到信标。','已收到其他设备的应答。','已产生失重和冲击信号。'];
        for (const button of document.querySelectorAll('[data-event]')) button.addEventListener('click',()=>{
            const type = Number(button.dataset.event);
            const accepted = device._sim_event(type);
            byId('event-feedback').textContent = accepted ? events[type] :
                type===3 ? '摔倒事件仍在处理或处于冷却时间。' : '当前正在发射，请稍后再试。';
            survey();
        });
        byId('reboot').addEventListener('click',()=>location.reload());
        requestAnimationFrame(step);
    } catch (error) {
        console.error(error);
        loading.textContent = '启动失败。请使用支持 WebAssembly 的浏览器打开。';
    }
})();
