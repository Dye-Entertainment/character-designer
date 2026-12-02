const OUTPUT_SIZE = 256;
const GUIDE_FRACTION = 0.62;
const FACE_CENTER_Y = 0.52;
const FACE_RADIUS_Y = 0.47;
// Guide lines shared by all views (the engine's face scan expects them: face_scan.h).
const EYE_LINE = 0.45;
const MOUTH_LINE = 0.7;
// Side views look to the right with the nose tip near this line.
const PROFILE_NOSE_X = 0.74;
const PREVIEW_DELAY_MS = 90;

// engine: the view index of cd_set_face_view. mirror: whether a picture of this side usually
// has to be mirrored so the face looks to the right.
export const FACE_VIEWS = [
    { id: 'front', label: 'Front', engine: 0, mirror: false, tip: 'Look into the camera. Fit your face in the oval, eyes on the line.' },
    { id: 'right', label: 'Right side', engine: 1, mirror: false, tip: 'Turn your head to the left so the camera sees your right cheek and ear.' },
    { id: 'left', label: 'Left side', engine: 2, mirror: true, tip: 'Turn your head to the right so the camera sees your left cheek and ear.' },
];

const $ = (id) => document.getElementById(id);

function clamp(value, min, max) {
    return Math.min(max, Math.max(min, value));
}

function newCanvas() {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = OUTPUT_SIZE;
    return canvas;
}

// Face capture with several views. Every view is aligned on the same guide lines (eyes and
// mouth), so the engine can measure the front picture and the side outlines on one scale.
// While the dialog is open, every change is sent to onPreview so the 3D head updates live.
export class FaceCapture {
    constructor({ onPreview, onApply, onCancel, onViewChange }) {
        this.onPreview = onPreview;
        this.onApply = onApply;
        this.onCancel = onCancel;
        this.onViewChange = onViewChange;
        this.modal = $('face-modal');
        this.video = $('face-video');
        this.cameraStep = $('face-step-camera');
        this.adjustStep = $('face-step-adjust');
        this.controls = $('face-controls');
        this.errorBox = $('camera-error');
        this.preview = $('face-adjust-canvas');
        this.previewContext = this.preview.getContext('2d');
        this.work = newCanvas();
        this.workContext = this.work.getContext('2d', { willReadFrequently: true });
        this.stream = null;
        this.cameraRequest = 0;
        this.facingMode = 'user';
        this.pointers = new Map();
        this.pinchStart = null;
        this.previewTimer = 0;
        this.views = {};
        for (const view of FACE_VIEWS) {
            const canvas = newCanvas();
            this.views[view.id] = {
                ...view,
                source: null,
                state: this.defaultState(view),
                canvas,
                context: canvas.getContext('2d', { willReadFrequently: true }),
                rgba: null,
                thumb: null,
            };
        }
        this.current = 'front';
        this.lastSource = null;
        this.buildViewTabs();
        this.bind();
    }

    defaultState(view) {
        return {
            offsetX: 0,
            offsetY: 0,
            zoom: 1,
            rotate: 0,
            mirror: view.mirror,
            brightness: 0,
            contrast: 0,
            saturation: 0,
            warmth: 0,
            feather: 0.14,
            width: 0.4,
        };
    }

    get view() {
        return this.views[this.current];
    }

    get isSide() {
        return this.current !== 'front';
    }

    buildViewTabs() {
        const container = $('face-views');
        for (const view of FACE_VIEWS) {
            const thumb = document.createElement('canvas');
            thumb.width = thumb.height = 64;
            const button = document.createElement('button');
            button.className = 'view-tab';
            button.setAttribute('role', 'tab');
            button.dataset.view = view.id;
            const label = document.createElement('span');
            label.className = 'view-tab-label';
            label.textContent = view.label;
            const status = document.createElement('span');
            status.className = 'view-tab-status';
            button.append(thumb, label, status);
            button.addEventListener('click', () => this.selectView(view.id));
            container.append(button);
            this.views[view.id].thumb = thumb;
            this.views[view.id].tab = button;
            this.views[view.id].status = status;
        }
    }

    bind() {
        $('face-close').addEventListener('click', () => this.cancel());
        $('face-cancel').addEventListener('click', () => this.cancel());
        this.modal.addEventListener('click', (event) => {
            if (event.target === this.modal) this.cancel();
        });
        document.addEventListener('keydown', (event) => {
            if (event.key === 'Escape' && !this.modal.hidden) this.cancel();
        });
        $('face-shoot').addEventListener('click', () => this.captureFromVideo());
        $('face-flip').addEventListener('click', () => {
            this.facingMode = this.facingMode === 'user' ? 'environment' : 'user';
            this.startCamera();
        });
        $('face-file').addEventListener('change', (event) => this.loadFile(event.target.files[0]));
        $('face-reuse').addEventListener('click', () => {
            if (this.lastSource) this.useSource(this.lastSource);
        });
        $('face-retake').addEventListener('click', () => this.showCameraStep());
        $('face-remove').addEventListener('click', () => this.removeView());
        $('face-apply').addEventListener('click', () => this.apply());
        $('adj-mirror').addEventListener('click', () => {
            this.view.state.mirror = !this.view.state.mirror;
            this.render();
        });

        const sliders = {
            'adj-zoom': 'zoom',
            'adj-rotate': 'rotate',
            'adj-brightness': 'brightness',
            'adj-contrast': 'contrast',
            'adj-saturation': 'saturation',
            'adj-warmth': 'warmth',
            'adj-feather': 'feather',
            'adj-width': 'width',
        };
        for (const [id, key] of Object.entries(sliders)) {
            $(id).addEventListener('input', (event) => {
                this.view.state[key] = parseFloat(event.target.value);
                this.render();
            });
        }
        $('adj-match-skin').addEventListener('change', () => this.schedulePreview());

        this.preview.addEventListener('pointerdown', (event) => this.onPointerDown(event));
        this.preview.addEventListener('pointermove', (event) => this.onPointerMove(event));
        const end = (event) => this.onPointerUp(event);
        this.preview.addEventListener('pointerup', end);
        this.preview.addEventListener('pointercancel', end);
        this.preview.addEventListener('wheel', (event) => {
            event.preventDefault();
            this.setZoom(this.view.state.zoom * Math.exp(-event.deltaY * 0.0015));
        }, { passive: false });
    }

    // Pictures saved from an earlier session (aligned outputs, no source): { front: {rgba,
    // width, height}, right: ..., left: ... }.
    setSavedViews(saved) {
        for (const view of FACE_VIEWS) {
            const entry = this.views[view.id];
            const picture = saved[view.id];
            entry.source = null;
            entry.state = this.defaultState(view);
            entry.rgba = null;
            entry.context.clearRect(0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
            if (picture) {
                const image = new ImageData(new Uint8ClampedArray(picture.rgba), picture.width, picture.height);
                entry.context.putImageData(image, 0, 0);
                entry.rgba = new Uint8Array(picture.rgba);
            }
            this.updateTab(entry);
        }
    }

    open(viewId = 'front') {
        this.modal.hidden = false;
        this.selectView(viewId);
    }

    hide() {
        clearTimeout(this.previewTimer);
        this.stopCamera();
        this.modal.hidden = true;
    }

    cancel() {
        this.hide();
        this.onCancel();
    }

    selectView(id) {
        this.current = id;
        for (const view of Object.values(this.views)) {
            view.tab.setAttribute('aria-selected', String(view.id === id));
        }
        this.controls.classList.toggle('side', this.isSide);
        $('camera-tip').textContent = this.view.tip;
        $('face-remove').hidden = !this.view.rgba;
        if (this.view.rgba) this.showAdjustStep();
        else this.showCameraStep();
        this.onViewChange(id);
    }

    showCameraStep() {
        this.cameraStep.hidden = false;
        this.adjustStep.hidden = true;
        this.controls.hidden = true;
        $('face-file').value = '';
        const reuse = $('face-reuse');
        reuse.hidden = !this.lastSource;
        this.startCamera();
    }

    showAdjustStep() {
        this.stopCamera();
        this.cameraStep.hidden = true;
        this.adjustStep.hidden = false;
        // Saved pictures from an earlier visit have no source left to move or recolour.
        this.controls.hidden = !this.view.source;
        $('face-remove').hidden = false;
        this.syncSliders();
        this.render();
    }

    async startCamera() {
        this.stopCamera();
        this.errorBox.hidden = true;
        // Only the latest request may keep its stream (views can be switched while one starts).
        const request = ++this.cameraRequest;
        if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
            this.showCameraError('Camera access is not available in this browser. You can upload a picture instead.');
            return;
        }
        try {
            const stream = await navigator.mediaDevices.getUserMedia({
                video: { facingMode: this.facingMode, width: { ideal: 1280 }, height: { ideal: 1280 } },
                audio: false,
            });
            if (request !== this.cameraRequest || this.modal.hidden || this.cameraStep.hidden) {
                for (const track of stream.getTracks()) track.stop();
                return;
            }
            this.stream = stream;
            this.video.srcObject = stream;
            this.video.classList.toggle('environment', this.facingMode === 'environment');
            await this.video.play().catch(() => {});
        } catch (error) {
            if (request !== this.cameraRequest) return;
            const denied = error && (error.name === 'NotAllowedError' || error.name === 'SecurityError');
            this.showCameraError(denied
                ? 'Camera permission was denied. Allow camera access in your browser settings, or upload a picture instead.'
                : 'No camera could be started. You can upload a picture instead.');
        }
    }

    showCameraError(message) {
        this.errorBox.textContent = message;
        this.errorBox.hidden = false;
    }

    stopCamera() {
        ++this.cameraRequest;
        if (this.stream) {
            for (const track of this.stream.getTracks()) track.stop();
            this.stream = null;
        }
        this.video.srcObject = null;
    }

    captureFromVideo() {
        const width = this.video.videoWidth;
        const height = this.video.videoHeight;
        if (!width || !height) {
            this.showCameraError('The camera is not ready yet. Try again in a moment, or upload a picture.');
            return;
        }
        const canvas = document.createElement('canvas');
        canvas.width = width;
        canvas.height = height;
        canvas.getContext('2d').drawImage(this.video, 0, 0, width, height);
        this.useSource({ image: canvas, width, height });
    }

    loadFile(file) {
        if (!file) return;
        const url = URL.createObjectURL(file);
        const image = new Image();
        image.onload = () => {
            URL.revokeObjectURL(url);
            this.useSource({ image, width: image.naturalWidth, height: image.naturalHeight });
        };
        image.onerror = () => {
            URL.revokeObjectURL(url);
            this.showCameraError('That image could not be opened.');
        };
        image.src = url;
    }

    // source: { image, width, height }. A picture shared by several views (a reference sheet)
    // starts zoomed out so the matching head can be found on it.
    useSource(source) {
        const view = this.view;
        view.source = source;
        view.state = this.defaultState(view);
        const shared = this.lastSource === source;
        this.lastSource = source;
        const guideHeight = Math.min(source.width, source.height) * GUIDE_FRACTION;
        view.baseScale = (OUTPUT_SIZE * FACE_RADIUS_Y * 2) / guideHeight;
        if (shared) view.state.zoom = clamp(GUIDE_FRACTION * 0.9, 0.3, 6);
        this.showAdjustStep();
    }

    removeView() {
        const view = this.view;
        view.source = null;
        view.rgba = null;
        view.state = this.defaultState(view);
        view.context.clearRect(0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
        this.updateTab(view);
        this.schedulePreview();
        this.showCameraStep();
    }

    syncSliders() {
        const state = this.view.state;
        $('adj-zoom').value = state.zoom;
        $('adj-rotate').value = state.rotate;
        $('adj-brightness').value = state.brightness;
        $('adj-contrast').value = state.contrast;
        $('adj-saturation').value = state.saturation;
        $('adj-warmth').value = state.warmth;
        $('adj-feather').value = state.feather;
        $('adj-width').value = state.width;
        $('adj-mirror').setAttribute('aria-pressed', String(state.mirror));
    }

    setZoom(zoom) {
        if (!this.view.source) return;
        this.view.state.zoom = clamp(zoom, 0.3, 6);
        $('adj-zoom').value = this.view.state.zoom;
        this.render();
    }

    previewScale() {
        const rect = this.preview.getBoundingClientRect();
        return rect.width > 0 ? OUTPUT_SIZE / rect.width : 1;
    }

    onPointerDown(event) {
        if (!this.view.source) return;
        this.preview.setPointerCapture(event.pointerId);
        this.pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
        if (this.pointers.size === 2) {
            const [a, b] = [...this.pointers.values()];
            this.pinchStart = { distance: Math.hypot(a.x - b.x, a.y - b.y), zoom: this.view.state.zoom };
        }
    }

    onPointerMove(event) {
        const previous = this.pointers.get(event.pointerId);
        if (!previous) return;
        const current = { x: event.clientX, y: event.clientY };
        this.pointers.set(event.pointerId, current);
        if (this.pointers.size === 2 && this.pinchStart) {
            const [a, b] = [...this.pointers.values()];
            const distance = Math.hypot(a.x - b.x, a.y - b.y);
            this.setZoom(this.pinchStart.zoom * (distance / Math.max(this.pinchStart.distance, 1)));
            return;
        }
        if (this.pointers.size === 1) {
            const scale = this.previewScale();
            this.view.state.offsetX += (current.x - previous.x) * scale;
            this.view.state.offsetY += (current.y - previous.y) * scale;
            this.render();
        }
    }

    onPointerUp(event) {
        this.pointers.delete(event.pointerId);
        if (this.pointers.size < 2) this.pinchStart = null;
    }

    // Draws the view's source with its adjustments into the view's 256x256 canvas. The front
    // view is masked to the face oval; side views keep their background, which the engine
    // traces the head outline against.
    renderView(view) {
        if (!view.source) return;
        const context = this.workContext;
        const size = OUTPUT_SIZE;
        const state = view.state;
        context.setTransform(1, 0, 0, 1, 0, 0);
        context.clearRect(0, 0, size, size);
        const scale = view.baseScale * state.zoom;
        const centerY = view.id === 'front' ? FACE_CENTER_Y : 0.5;
        context.translate(size / 2 + state.offsetX, size * centerY + state.offsetY);
        context.rotate((state.rotate * Math.PI) / 180);
        context.scale(state.mirror ? -scale : scale, scale);
        context.drawImage(view.source.image, -view.source.width / 2, -view.source.height / 2);
        context.setTransform(1, 0, 0, 1, 0, 0);

        const image = context.getImageData(0, 0, size, size);
        const data = image.data;
        const contrast = 1 + state.contrast;
        const brightness = state.brightness * 255;
        const saturation = 1 + state.saturation;
        const warmth = state.warmth * 60;
        const masked = view.id === 'front';

        for (let y = 0; y < size; y++) {
            for (let x = 0; x < size; x++) {
                const i = (y * size + x) * 4;
                let r = data[i];
                let g = data[i + 1];
                let b = data[i + 2];
                r = (r - 128) * contrast + 128 + brightness + warmth;
                g = (g - 128) * contrast + 128 + brightness + warmth * 0.25;
                b = (b - 128) * contrast + 128 + brightness - warmth;
                const luma = 0.299 * r + 0.587 * g + 0.114 * b;
                data[i] = clamp(luma + (r - luma) * saturation, 0, 255);
                data[i + 1] = clamp(luma + (g - luma) * saturation, 0, 255);
                data[i + 2] = clamp(luma + (b - luma) * saturation, 0, 255);
                if (masked) {
                    const u = ((x + 0.5) / size - 0.5) / state.width;
                    const v = ((y + 0.5) / size - FACE_CENTER_Y) / FACE_RADIUS_Y;
                    const edge = clamp((1 - Math.sqrt(u * u + v * v)) / state.feather, 0, 1);
                    data[i + 3] = Math.round(data[i + 3] * edge * edge * (3 - 2 * edge));
                }
            }
        }
        view.context.putImageData(image, 0, 0);
        view.rgba = new Uint8Array(data.buffer.slice(0));
    }

    render() {
        const view = this.view;
        this.renderView(view);
        this.updateTab(view);
        this.drawPreview(view);
        this.schedulePreview();
    }

    drawPreview(view) {
        const context = this.previewContext;
        const size = OUTPUT_SIZE;
        context.clearRect(0, 0, size, size);
        if (!view.rgba) return;
        if (view.id === 'front') {
            const skin = this.averageSkin(view.rgba);
            context.fillStyle = `rgb(${skin.r}, ${skin.g}, ${skin.b})`;
            context.fillRect(0, 0, size, size);
        }
        context.drawImage(view.canvas, 0, 0);

        context.save();
        context.strokeStyle = 'rgba(255, 255, 255, 0.85)';
        context.setLineDash([5, 4]);
        context.lineWidth = 1.2;
        context.beginPath();
        if (view.id === 'front') {
            context.ellipse(size / 2, size * FACE_CENTER_Y, size * view.state.width, size * FACE_RADIUS_Y, 0, 0, Math.PI * 2);
        } else {
            context.ellipse(size * 0.45, size * 0.48, size * 0.27, size * 0.42, 0, 0, Math.PI * 2);
            context.moveTo(size * PROFILE_NOSE_X, size * 0.3);
            context.lineTo(size * PROFILE_NOSE_X, size * 0.82);
        }
        context.stroke();
        context.setLineDash([]);
        context.strokeStyle = 'rgba(79, 140, 255, 0.9)';
        context.fillStyle = 'rgba(79, 140, 255, 0.95)';
        context.font = '600 10px system-ui, sans-serif';
        const guide = (v, label) => {
            context.beginPath();
            context.moveTo(size * 0.12, size * v);
            context.lineTo(size * 0.86, size * v);
            context.stroke();
            context.fillText(label, size * 0.87, size * v + 3);
        };
        guide(EYE_LINE, 'eyes');
        guide(MOUTH_LINE, 'mouth');
        if (view.id !== 'front') {
            context.fillText('nose →', size * PROFILE_NOSE_X - 40, size * 0.28);
        }
        context.restore();
    }

    updateTab(view) {
        const thumb = view.thumb.getContext('2d');
        thumb.clearRect(0, 0, 64, 64);
        if (view.rgba) thumb.drawImage(view.canvas, 0, 0, 64, 64);
        view.tab.classList.toggle('done', Boolean(view.rgba));
        view.status.textContent = view.rgba ? 'Added' : view.id === 'front' ? 'Needed for the face' : 'Optional';
        $('face-apply').disabled = !Object.values(this.views).some((entry) => entry.rgba);
    }

    // The engine scan result (cd_get_face_shape) for the readout below the 3D head.
    showScanResult(text) {
        $('face-scan-info').textContent = text;
    }

    averageSkin(rgba) {
        const size = OUTPUT_SIZE;
        let r = 0;
        let g = 0;
        let b = 0;
        let count = 0;
        const regions = [
            [0.3, 0.58], [0.7, 0.58], [0.5, 0.3], [0.38, 0.62], [0.62, 0.62],
        ];
        for (const [cu, cv] of regions) {
            for (let dy = -6; dy <= 6; dy++) {
                for (let dx = -6; dx <= 6; dx++) {
                    const x = Math.round(cu * size) + dx;
                    const y = Math.round(cv * size) + dy;
                    const i = (y * size + x) * 4;
                    if (rgba[i + 3] < 200) continue;
                    r += rgba[i];
                    g += rgba[i + 1];
                    b += rgba[i + 2];
                    count++;
                }
            }
        }
        if (count === 0) return { r: 224, g: 172, b: 135 };
        return { r: Math.round(r / count), g: Math.round(g / count), b: Math.round(b / count) };
    }

    // { front, right, left }: each { rgba, width, height } or null, plus skinHex for the body
    // when the front picture's skin colour is to be used.
    collect() {
        const result = {};
        for (const view of FACE_VIEWS) {
            const entry = this.views[view.id];
            result[view.id] = entry.rgba ? { rgba: entry.rgba, width: OUTPUT_SIZE, height: OUTPUT_SIZE, canvas: entry.canvas } : null;
        }
        const front = this.views.front;
        result.skinHex = null;
        if (front.rgba && front.source && $('adj-match-skin').checked) {
            const skin = this.averageSkin(front.rgba);
            result.skinHex = '#' + [skin.r, skin.g, skin.b].map((c) => c.toString(16).padStart(2, '0')).join('');
        }
        return result;
    }

    schedulePreview() {
        clearTimeout(this.previewTimer);
        this.previewTimer = setTimeout(() => this.onPreview(this.collect()), PREVIEW_DELAY_MS);
    }

    apply() {
        const views = this.collect();
        for (const view of FACE_VIEWS) {
            if (views[view.id]) views[view.id].dataUrl = this.views[view.id].canvas.toDataURL('image/png');
        }
        this.hide();
        this.onApply(views);
    }
}

export async function decodeFaceDataUrl(dataUrl) {
    const image = new Image();
    image.src = dataUrl;
    await image.decode();
    const canvas = newCanvas();
    const context = canvas.getContext('2d', { willReadFrequently: true });
    context.drawImage(image, 0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
    const data = context.getImageData(0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
    return { rgba: new Uint8Array(data.data.buffer.slice(0)), width: OUTPUT_SIZE, height: OUTPUT_SIZE };
}
