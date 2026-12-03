const OUTPUT_SIZE = 256;
const GUIDE_FRACTION = 0.62;
const FACE_CENTER_Y = 0.52;
const FACE_RADIUS_Y = 0.47;
// Guide lines shared by all views (the engine's face scan expects them: face_scan.h).
const EYE_LINE = 0.45;
const MOUTH_LINE = 0.7;
// Side views look to the right with the nose tip near this line.
const PROFILE_NOSE_X = 0.74;
// Head pictures: each view zoomed out by this much around its anchor and not cut to the face,
// so the engine can trace the whole head with its hair (HEAD_VIEW_SCALE in face_scan.h).
const HEAD_SCALE = 0.5;
// The head pictures have twice the resolution of the views, for the spikes and strands of hair.
const HEAD_SIZE = 512;
const PREVIEW_DELAY_MS = 90;
// How close (in picture pixels of the 256 x 256 output) a pointer has to be to grab a dot.
const DOT_GRAB_RADIUS = 14;

// Landmark dots, in the order of cd_set_face_dots. u and v are where a dot starts when the scan
// has not found the feature yet (on the guide lines).
const EYE_COLOR = '#4f8cff';
const FRONT_DOTS = [
    { label: 'Eye', color: EYE_COLOR, u: 0.32, v: EYE_LINE },
    { label: 'Eye', color: EYE_COLOR, u: 0.68, v: EYE_LINE },
    { label: 'Nose', color: '#ff9f43', u: 0.5, v: 0.57 },
    { label: 'Mouth', color: '#ff5d73', u: 0.5, v: 0.68 },
    { label: 'Chin', color: '#3ddc97', u: 0.5, v: 0.9 },
    { label: 'Ear', color: '#c08cff', u: 0.13, v: 0.51 },
    { label: 'Ear', color: '#c08cff', u: 0.87, v: 0.51 },
];
const SIDE_DOTS = [
    { label: 'Eye', color: EYE_COLOR, u: 0.6, v: EYE_LINE },
    { label: 'Nose', color: '#ff9f43', u: PROFILE_NOSE_X, v: 0.57 },
    { label: 'Mouth', color: '#ff5d73', u: 0.71, v: MOUTH_LINE },
    { label: 'Chin', color: '#3ddc97', u: 0.67, v: 0.88 },
];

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

function newCanvas(size = OUTPUT_SIZE) {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = size;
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
        this.headWork = newCanvas(HEAD_SIZE);
        this.headWorkContext = this.headWork.getContext('2d', { willReadFrequently: true });
        this.stream = null;
        this.cameraRequest = 0;
        this.facingMode = 'user';
        this.pointers = new Map();
        this.pinchStart = null;
        this.dotDrag = null;
        this.previewTimer = 0;
        this.views = {};
        for (const view of FACE_VIEWS) {
            const canvas = newCanvas();
            const headCanvas = newCanvas(HEAD_SIZE);
            this.views[view.id] = {
                ...view,
                source: null,
                state: this.defaultState(view),
                canvas,
                context: canvas.getContext('2d', { willReadFrequently: true }),
                rgba: null,
                headCanvas,
                headContext: headCanvas.getContext('2d', { willReadFrequently: true }),
                headRgba: null,
                thumb: null,
                // Dots where the engine's scan found the landmarks: [[u, v], ...] or null.
                detected: null,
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
            // Dots moved by hand, in picture coordinates (see toPicture), or null while the
            // landmarks are found by the scan.
            dots: null,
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
        $('face-dots-reset').addEventListener('click', () => {
            this.view.state.dots = null;
            this.render();
        });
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
    // width, height, dots, head}, right: ..., left: ... }; head is the head picture or null.
    setSavedViews(saved) {
        for (const view of FACE_VIEWS) {
            const entry = this.views[view.id];
            const picture = saved[view.id];
            entry.source = null;
            entry.state = this.defaultState(view);
            entry.rgba = null;
            entry.headRgba = null;
            entry.context.clearRect(0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
            entry.headContext.clearRect(0, 0, HEAD_SIZE, HEAD_SIZE);
            entry.detected = null;
            if (picture) {
                const image = new ImageData(new Uint8ClampedArray(picture.rgba), picture.width, picture.height);
                entry.context.putImageData(image, 0, 0);
                entry.rgba = new Uint8Array(picture.rgba);
                if (picture.head) {
                    const head = new ImageData(new Uint8ClampedArray(picture.head.rgba), picture.head.width, picture.head.height);
                    entry.headContext.putImageData(head, 0, 0);
                    entry.headRgba = new Uint8Array(picture.head.rgba);
                }
                // Without a source picture the dots are in output pixels.
                if (picture.dots) entry.state.dots = toPairs(picture.dots).map(([u, v]) => [u * OUTPUT_SIZE, v * OUTPUT_SIZE]);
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
        $('face-dots-tip').textContent = this.isSide
            ? 'Drag the dots onto the eye, the tip of the nose, the mouth and the chin.'
            : 'Drag the dots onto the eyes, the bottom of the nose, the mouth, the chin and the ears.';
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
        // Saved pictures from an earlier visit have no source left to move or recolour (their
        // dots can still be moved).
        this.controls.hidden = !this.view.source;
        $('face-remove').hidden = false;
        this.updateDotsUi();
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
        view.headRgba = null;
        view.state = this.defaultState(view);
        view.context.clearRect(0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
        view.headContext.clearRect(0, 0, HEAD_SIZE, HEAD_SIZE);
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

    // Pointer position in output pixels.
    eventToOutput(event) {
        const rect = this.preview.getBoundingClientRect();
        const scale = this.previewScale();
        return [(event.clientX - rect.left) * scale, (event.clientY - rect.top) * scale];
    }

    onPointerDown(event) {
        const view = this.view;
        if (!view.rgba) return;
        // A dot under the pointer is moved; anywhere else the picture is.
        if (this.pointers.size === 0) {
            const point = this.eventToOutput(event);
            const positions = this.dotPositions(view);
            const radius = Math.max(DOT_GRAB_RADIUS, 22 * this.previewScale());
            let best = -1;
            let bestDistance = radius;
            positions.forEach(([x, y], index) => {
                const distance = Math.hypot(x - point[0], y - point[1]);
                if (distance < bestDistance) {
                    best = index;
                    bestDistance = distance;
                }
            });
            if (best >= 0) {
                event.preventDefault();
                this.preview.setPointerCapture(event.pointerId);
                if (!view.state.dots) view.state.dots = positions.map((p) => this.toPicture(view, p));
                this.dotDrag = { pointerId: event.pointerId, index: best };
                return;
            }
        }
        if (!view.source) return;
        this.preview.setPointerCapture(event.pointerId);
        this.pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
        if (this.pointers.size === 2) {
            const [a, b] = [...this.pointers.values()];
            this.pinchStart = { distance: Math.hypot(a.x - b.x, a.y - b.y), zoom: this.view.state.zoom };
        }
    }

    onPointerMove(event) {
        if (this.dotDrag && this.dotDrag.pointerId === event.pointerId) {
            const [x, y] = this.eventToOutput(event);
            const view = this.view;
            view.state.dots[this.dotDrag.index] = this.toPicture(view, [clamp(x, 0, OUTPUT_SIZE), clamp(y, 0, OUTPUT_SIZE)]);
            this.onDotsMoved();
            return;
        }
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
        if (this.dotDrag && this.dotDrag.pointerId === event.pointerId) this.dotDrag = null;
        this.pointers.delete(event.pointerId);
        if (this.pointers.size < 2) this.pinchStart = null;
    }

    // Draws the view's source with its adjustments into the view's 256x256 canvas. The front
    // view is masked to the face oval; side views keep their background, which the engine
    // traces the head outline against. The head picture is the same view zoomed out by
    // HEAD_SCALE around the view's anchor and never masked, for the head outline and the hair.
    renderView(view) {
        if (!view.source) return;
        const masked = view.id === 'front';
        const image = this.drawSource(view, 1, this.workContext, OUTPUT_SIZE);
        this.adjustColors(image.data, OUTPUT_SIZE, view.state, masked ? this.faceOval(view) : null);
        view.context.putImageData(image, 0, 0);
        view.rgba = new Uint8Array(image.data.buffer.slice(0));

        const head = this.drawSource(view, HEAD_SCALE, this.headWorkContext, HEAD_SIZE);
        this.adjustColors(head.data, HEAD_SIZE, view.state, null);
        view.headContext.putImageData(head, 0, 0);
        view.headRgba = new Uint8Array(head.data.buffer.slice(0));
    }

    // The source placed like renderView places it, then zoomed by `zoom` around the anchor (the
    // middle of the output, at the face centre line for the front), drawn at `size` pixels.
    drawSource(view, zoom, context, size) {
        const state = view.state;
        context.setTransform(1, 0, 0, 1, 0, 0);
        context.clearRect(0, 0, size, size);
        const resolution = size / OUTPUT_SIZE;
        const scale = view.baseScale * state.zoom * zoom * resolution;
        const centerY = view.id === 'front' ? FACE_CENTER_Y : 0.5;
        context.translate(size / 2 + state.offsetX * zoom * resolution, size * centerY + state.offsetY * zoom * resolution);
        context.rotate((state.rotate * Math.PI) / 180);
        context.scale(state.mirror ? -scale : scale, scale);
        context.drawImage(view.source.image, -view.source.width / 2, -view.source.height / 2);
        context.setTransform(1, 0, 0, 1, 0, 0);
        return context.getImageData(0, 0, size, size);
    }

    // Brightness, contrast, saturation and warmth of the view, and with an oval the face mask.
    adjustColors(data, size, state, oval) {
        const contrast = 1 + state.contrast;
        const brightness = state.brightness * 255;
        const saturation = 1 + state.saturation;
        const warmth = state.warmth * 60;
        const ovalCos = oval ? Math.cos(-oval.angle) : 1;
        const ovalSin = oval ? Math.sin(-oval.angle) : 0;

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
                if (oval) {
                    const du = (x + 0.5) / size - oval.cx;
                    const dv = (y + 0.5) / size - oval.cy;
                    const u = (ovalCos * du - ovalSin * dv) / oval.rx;
                    const v = (ovalSin * du + ovalCos * dv) / oval.ry;
                    const edge = clamp((1 - Math.sqrt(u * u + v * v)) / state.feather, 0, 1);
                    data[i + 3] = Math.round(data[i + 3] * edge * edge * (3 - 2 * edge));
                }
            }
        }
    }

    render() {
        const view = this.view;
        this.renderView(view);
        this.updateTab(view);
        this.drawPreview(view);
        this.updateDotsUi();
        this.schedulePreview();
    }

    onDotsMoved() {
        const view = this.view;
        // The front picture's mask follows the dots.
        if (view.id === 'front' && view.source) {
            this.renderView(view);
            this.updateTab(view);
        }
        this.drawPreview(view);
        this.updateDotsUi();
        this.schedulePreview();
    }

    updateDotsUi() {
        const manual = Boolean(this.view.state.dots);
        $('face-dots-reset').hidden = !manual;
        $('face-dots-state').textContent = manual ? 'Placed by hand' : 'Found by the scan';
    }

    // The transform of renderView, from source picture pixels to output pixels; null for saved
    // pictures without a source (their dots are kept in output pixels).
    pictureTransform(view) {
        if (!view.source) return null;
        const state = view.state;
        const scale = view.baseScale * state.zoom;
        const angle = (state.rotate * Math.PI) / 180;
        return {
            x: OUTPUT_SIZE / 2 + state.offsetX,
            y: OUTPUT_SIZE * (view.id === 'front' ? FACE_CENTER_Y : 0.5) + state.offsetY,
            cos: Math.cos(angle),
            sin: Math.sin(angle),
            scaleX: state.mirror ? -scale : scale,
            scaleY: scale,
            halfWidth: view.source.width / 2,
            halfHeight: view.source.height / 2,
        };
    }

    toOutput(view, [px, py]) {
        const t = this.pictureTransform(view);
        if (!t) return [px, py];
        const x = (px - t.halfWidth) * t.scaleX;
        const y = (py - t.halfHeight) * t.scaleY;
        return [t.x + t.cos * x - t.sin * y, t.y + t.sin * x + t.cos * y];
    }

    // Output pixels to picture coordinates, so moved dots stay on the face when the picture is
    // moved, zoomed, turned or mirrored afterwards.
    toPicture(view, [ox, oy]) {
        const t = this.pictureTransform(view);
        if (!t) return [ox, oy];
        const dx = ox - t.x;
        const dy = oy - t.y;
        const x = t.cos * dx + t.sin * dy;
        const y = -t.sin * dx + t.cos * dy;
        return [x / t.scaleX + t.halfWidth, y / t.scaleY + t.halfHeight];
    }

    dotSpecs(view) {
        return view.id === 'front' ? FRONT_DOTS : SIDE_DOTS;
    }

    // The dots of a view in output pixels: moved by hand, found by the scan, or the defaults.
    dotPositions(view) {
        const specs = this.dotSpecs(view);
        if (view.state.dots) return view.state.dots.map((p) => this.toOutput(view, p));
        if (view.detected && view.detected.length === specs.length) {
            return view.detected.map(([u, v]) => [u * OUTPUT_SIZE, v * OUTPUT_SIZE]);
        }
        return specs.map((spec) => [spec.u * OUTPUT_SIZE, spec.v * OUTPUT_SIZE]);
    }

    // Hand placed dots as [u, v, u, v, ...] for the engine (cd_set_face_dots), or null. The
    // front's eyes and ears are sorted left to right, whatever way the picture is mirrored.
    dotValues(view) {
        if (!view.state.dots) return null;
        const points = this.dotPositions(view).map(([x, y]) => [x / OUTPUT_SIZE, y / OUTPUT_SIZE]);
        if (view.id === 'front') {
            if (points[0][0] > points[1][0]) [points[0], points[1]] = [points[1], points[0]];
            if (points[5][0] > points[6][0]) [points[5], points[6]] = [points[6], points[5]];
        }
        return points.flat();
    }

    // The engine's dots (cd_get_face_shape "dots"): { front: [u, v, ...], right: ..., left: ... }.
    setDetected(dots) {
        for (const view of FACE_VIEWS) {
            const entry = this.views[view.id];
            const values = dots ? dots[view.id] : null;
            entry.detected = values && values.length ? toPairs(values) : null;
        }
        if (!this.modal.hidden && this.view.rgba && !this.adjustStep.hidden) this.drawPreview(this.view);
    }

    // The oval the front picture is cut to (normalised output coordinates): the guide oval, or
    // with dots placed by hand, an oval around them (ear to ear, forehead to chin).
    faceOval(view) {
        const state = view.state;
        if (view.id !== 'front' || !state.dots) {
            return { cx: 0.5, cy: FACE_CENTER_Y, rx: state.width, ry: FACE_RADIUS_Y, angle: 0 };
        }
        const p = this.dotPositions(view).map(([x, y]) => [x / OUTPUT_SIZE, y / OUTPUT_SIZE]);
        const center = [(p[0][0] + p[1][0]) / 2, (p[0][1] + p[1][1]) / 2];
        const across = [p[1][0] - p[0][0], p[1][1] - p[0][1]];
        const half = Math.max(Math.hypot(across[0], across[1]) / 2, 0.02);
        const angle = Math.atan2(across[1], Math.abs(across[0]) || 1e-4);
        const ax = [Math.cos(angle), Math.sin(angle)];
        const down = [-ax[1], ax[0]];
        const along = (point, axis) => (point[0] - center[0]) * axis[0] + (point[1] - center[1]) * axis[1];
        const chin = Math.max(along(p[4], down), half * 1.5);
        const ears = Math.abs(along(p[6], ax) - along(p[5], ax)) / 2;
        const rx = Math.max(ears * 1.02, half * 1.6) * (state.width / 0.4);
        const top = -chin * 0.95;
        const bottom = chin + 0.03;
        const middle = (top + bottom) / 2;
        return {
            cx: center[0] + down[0] * middle,
            cy: center[1] + down[1] * middle,
            rx,
            ry: (bottom - top) / 2,
            angle,
        };
    }

    drawPreview(view) {
        const context = this.previewContext;
        const size = OUTPUT_SIZE;
        context.clearRect(0, 0, size, size);
        if (!view.rgba) return;
        if (view.id === 'front') {
            const skin = this.averageSkin(view.rgba, this.skinPatches(view));
            context.fillStyle = `rgb(${skin.r}, ${skin.g}, ${skin.b})`;
            context.fillRect(0, 0, size, size);
        }
        context.drawImage(view.canvas, 0, 0);

        context.save();
        context.strokeStyle = 'rgba(255, 255, 255, 0.85)';
        context.setLineDash([5, 4]);
        context.lineWidth = 1.2;
        context.beginPath();
        const manual = Boolean(view.state.dots);
        if (view.id === 'front') {
            const oval = this.faceOval(view);
            context.ellipse(size * oval.cx, size * oval.cy, size * oval.rx, size * oval.ry, oval.angle, 0, Math.PI * 2);
        } else if (!manual) {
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
        // With dots placed by hand the picture does not have to follow the guide lines.
        if (!manual) {
            guide(EYE_LINE, 'eyes');
            guide(MOUTH_LINE, 'mouth');
            if (view.id !== 'front') {
                context.fillText('nose →', size * PROFILE_NOSE_X - 40, size * 0.28);
            }
        }
        context.restore();
        this.drawDots(view);
    }

    drawDots(view) {
        const context = this.previewContext;
        const specs = this.dotSpecs(view);
        const positions = this.dotPositions(view);
        const manual = Boolean(view.state.dots);
        context.save();
        // Lines between the dots: across the eyes, and down the middle of the face.
        context.strokeStyle = 'rgba(255, 255, 255, 0.55)';
        context.lineWidth = 1;
        context.setLineDash([2, 3]);
        context.beginPath();
        const chain = view.id === 'front' ? [[0, 1], [2, 3], [3, 4]] : [[1, 2], [2, 3]];
        for (const [a, b] of chain) {
            context.moveTo(...positions[a]);
            context.lineTo(...positions[b]);
        }
        context.stroke();
        context.setLineDash([]);
        context.font = '600 9px system-ui, sans-serif';
        context.textBaseline = 'middle';
        positions.forEach(([x, y], index) => {
            const spec = specs[index];
            context.beginPath();
            context.arc(x, y, 4.5, 0, Math.PI * 2);
            context.fillStyle = manual ? spec.color : 'rgba(20, 22, 30, 0.35)';
            context.fill();
            context.lineWidth = 1.6;
            context.strokeStyle = manual ? '#fff' : spec.color;
            context.stroke();
            const right = x < OUTPUT_SIZE - 40;
            context.textAlign = right ? 'left' : 'right';
            context.lineWidth = 2.5;
            context.strokeStyle = 'rgba(10, 12, 18, 0.8)';
            context.strokeText(spec.label, x + (right ? 7 : -7), y);
            context.fillStyle = '#fff';
            context.fillText(spec.label, x + (right ? 7 : -7), y);
        });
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

    // Where the front picture's skin is sampled: the cheeks and the forehead, from the dots.
    skinPatches(view) {
        if (!view.state.dots && !view.detected) {
            return [[0.3, 0.58], [0.7, 0.58], [0.5, 0.3], [0.38, 0.62], [0.62, 0.62]];
        }
        const p = this.dotPositions(view).map(([x, y]) => [x / OUTPUT_SIZE, y / OUTPUT_SIZE]);
        const eyes = [(p[0][0] + p[1][0]) / 2, (p[0][1] + p[1][1]) / 2];
        const half = Math.hypot(p[1][0] - p[0][0], p[1][1] - p[0][1]) / 2;
        const cheekV = eyes[1] + (p[2][1] - eyes[1]) * 0.75;
        return [
            [eyes[0] - half * 1.1, cheekV], [eyes[0] + half * 1.1, cheekV],
            [eyes[0], eyes[1] - half * 0.9], [eyes[0], eyes[1] + (p[2][1] - eyes[1]) * 0.45],
        ];
    }

    averageSkin(rgba, regions) {
        const size = OUTPUT_SIZE;
        let r = 0;
        let g = 0;
        let b = 0;
        let count = 0;
        for (const [cu, cv] of regions) {
            for (let dy = -6; dy <= 6; dy++) {
                for (let dx = -6; dx <= 6; dx++) {
                    const x = Math.round(cu * size) + dx;
                    const y = Math.round(cv * size) + dy;
                    if (x < 0 || y < 0 || x >= size || y >= size) continue;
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

    // { front, right, left }: each { rgba, width, height, dots, head } or null (head: the head
    // picture { rgba, width, height } or null), plus skinHex for the body
    // when the front picture's skin colour is to be used.
    collect() {
        const result = {};
        for (const view of FACE_VIEWS) {
            const entry = this.views[view.id];
            const head = entry.headRgba ? { rgba: entry.headRgba, width: HEAD_SIZE, height: HEAD_SIZE } : null;
            result[view.id] = entry.rgba
                ? { rgba: entry.rgba, width: OUTPUT_SIZE, height: OUTPUT_SIZE, canvas: entry.canvas, dots: this.dotValues(entry), head }
                : null;
        }
        const front = this.views.front;
        result.skinHex = null;
        if (front.rgba && front.source && $('adj-match-skin').checked) {
            const skin = this.averageSkin(front.rgba, this.skinPatches(front));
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
            const picture = views[view.id];
            if (!picture) continue;
            picture.dataUrl = this.views[view.id].canvas.toDataURL('image/png');
            // WebP keeps the larger head pictures small enough for localStorage and, unlike JPEG,
            // keeps the transparent area outside the photo (the head scan skips it). Browsers
            // without a WebP encoder give PNG.
            if (picture.head) picture.head.dataUrl = this.views[view.id].headCanvas.toDataURL('image/webp', 0.9);
        }
        this.hide();
        this.onApply(views);
    }
}

// [a, b, c, d, ...] to [[a, b], [c, d], ...].
function toPairs(values) {
    const pairs = [];
    for (let i = 0; i + 1 < values.length; i += 2) pairs.push([values[i], values[i + 1]]);
    return pairs;
}

// Decodes a saved picture: a view (OUTPUT_SIZE) or, with `head`, a head picture (HEAD_SIZE).
export async function decodeFaceDataUrl(dataUrl, head = false) {
    const size = head ? HEAD_SIZE : OUTPUT_SIZE;
    const image = new Image();
    image.src = dataUrl;
    await image.decode();
    const canvas = newCanvas(size);
    const context = canvas.getContext('2d', { willReadFrequently: true });
    context.drawImage(image, 0, 0, size, size);
    const data = context.getImageData(0, 0, size, size);
    return { rgba: new Uint8Array(data.data.buffer.slice(0)), width: size, height: size };
}
