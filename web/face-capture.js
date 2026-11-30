const OUTPUT_SIZE = 256;
const GUIDE_FRACTION = 0.62;
const FACE_CENTER_Y = 0.52;
const FACE_RADIUS_Y = 0.47;

const $ = (id) => document.getElementById(id);

function clamp(value, min, max) {
    return Math.min(max, Math.max(min, value));
}

export class FaceCapture {
    constructor({ onApply }) {
        this.onApply = onApply;
        this.modal = $('face-modal');
        this.video = $('face-video');
        this.cameraStep = $('face-step-camera');
        this.adjustStep = $('face-step-adjust');
        this.errorBox = $('camera-error');
        this.preview = $('face-adjust-canvas');
        this.previewContext = this.preview.getContext('2d');
        this.output = document.createElement('canvas');
        this.output.width = this.output.height = OUTPUT_SIZE;
        this.outputContext = this.output.getContext('2d', { willReadFrequently: true });
        this.source = null;
        this.stream = null;
        this.facingMode = 'user';
        this.state = this.defaultState();
        this.pointers = new Map();
        this.pinchStart = null;
        this.bind();
    }

    defaultState() {
        return {
            offsetX: 0,
            offsetY: 0,
            zoom: 1,
            rotate: 0,
            brightness: 0,
            contrast: 0,
            saturation: 0,
            warmth: 0,
            feather: 0.14,
            width: 0.4,
        };
    }

    bind() {
        $('face-close').addEventListener('click', () => this.close());
        this.modal.addEventListener('click', (event) => {
            if (event.target === this.modal) this.close();
        });
        document.addEventListener('keydown', (event) => {
            if (event.key === 'Escape' && !this.modal.hidden) this.close();
        });
        $('face-shoot').addEventListener('click', () => this.captureFromVideo());
        $('face-flip').addEventListener('click', () => {
            this.facingMode = this.facingMode === 'user' ? 'environment' : 'user';
            this.startCamera();
        });
        $('face-file').addEventListener('change', (event) => this.loadFile(event.target.files[0]));
        $('face-retake').addEventListener('click', () => this.showCameraStep());
        $('face-apply').addEventListener('click', () => this.apply());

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
                this.state[key] = parseFloat(event.target.value);
                this.render();
            });
        }

        this.preview.addEventListener('pointerdown', (event) => this.onPointerDown(event));
        this.preview.addEventListener('pointermove', (event) => this.onPointerMove(event));
        const end = (event) => this.onPointerUp(event);
        this.preview.addEventListener('pointerup', end);
        this.preview.addEventListener('pointercancel', end);
        this.preview.addEventListener('wheel', (event) => {
            event.preventDefault();
            this.setZoom(this.state.zoom * Math.exp(-event.deltaY * 0.0015));
        }, { passive: false });
    }

    open() {
        this.modal.hidden = false;
        this.showCameraStep();
    }

    close() {
        this.stopCamera();
        this.modal.hidden = true;
    }

    showCameraStep() {
        this.cameraStep.hidden = false;
        this.adjustStep.hidden = true;
        $('face-file').value = '';
        this.startCamera();
    }

    async startCamera() {
        this.stopCamera();
        this.errorBox.hidden = true;
        if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
            this.showCameraError('Camera access is not available in this browser. You can upload a photo instead.');
            return;
        }
        try {
            this.stream = await navigator.mediaDevices.getUserMedia({
                video: { facingMode: this.facingMode, width: { ideal: 1280 }, height: { ideal: 1280 } },
                audio: false,
            });
            this.video.srcObject = this.stream;
            this.video.classList.toggle('environment', this.facingMode === 'environment');
            await this.video.play().catch(() => {});
        } catch (error) {
            const denied = error && (error.name === 'NotAllowedError' || error.name === 'SecurityError');
            this.showCameraError(denied
                ? 'Camera permission was denied. Allow camera access in your browser settings, or upload a photo instead.'
                : 'No camera could be started. You can upload a photo instead.');
        }
    }

    showCameraError(message) {
        this.errorBox.textContent = message;
        this.errorBox.hidden = false;
    }

    stopCamera() {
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
            this.showCameraError('The camera is not ready yet. Try again in a moment, or upload a photo.');
            return;
        }
        const canvas = document.createElement('canvas');
        canvas.width = width;
        canvas.height = height;
        const context = canvas.getContext('2d');
        context.drawImage(this.video, 0, 0, width, height);
        this.useSource(canvas, width, height);
    }

    loadFile(file) {
        if (!file) return;
        const url = URL.createObjectURL(file);
        const image = new Image();
        image.onload = () => {
            URL.revokeObjectURL(url);
            this.useSource(image, image.naturalWidth, image.naturalHeight);
        };
        image.onerror = () => {
            URL.revokeObjectURL(url);
            this.showCameraError('That image could not be opened.');
        };
        image.src = url;
    }

    useSource(source, width, height) {
        this.stopCamera();
        this.source = { image: source, width, height };
        this.state = this.defaultState();
        const guideHeight = Math.min(width, height) * GUIDE_FRACTION;
        this.baseScale = (OUTPUT_SIZE * FACE_RADIUS_Y * 2) / guideHeight;
        this.syncSliders();
        this.cameraStep.hidden = true;
        this.adjustStep.hidden = false;
        this.render();
    }

    syncSliders() {
        $('adj-zoom').value = this.state.zoom;
        $('adj-rotate').value = this.state.rotate;
        $('adj-brightness').value = this.state.brightness;
        $('adj-contrast').value = this.state.contrast;
        $('adj-saturation').value = this.state.saturation;
        $('adj-warmth').value = this.state.warmth;
        $('adj-feather').value = this.state.feather;
        $('adj-width').value = this.state.width;
    }

    setZoom(zoom) {
        this.state.zoom = clamp(zoom, 0.3, 4);
        $('adj-zoom').value = this.state.zoom;
        this.render();
    }

    previewScale() {
        const rect = this.preview.getBoundingClientRect();
        return rect.width > 0 ? OUTPUT_SIZE / rect.width : 1;
    }

    onPointerDown(event) {
        this.preview.setPointerCapture(event.pointerId);
        this.pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
        if (this.pointers.size === 2) {
            const [a, b] = [...this.pointers.values()];
            this.pinchStart = { distance: Math.hypot(a.x - b.x, a.y - b.y), zoom: this.state.zoom };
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
            this.state.offsetX += (current.x - previous.x) * scale;
            this.state.offsetY += (current.y - previous.y) * scale;
            this.render();
        }
    }

    onPointerUp(event) {
        this.pointers.delete(event.pointerId);
        if (this.pointers.size < 2) this.pinchStart = null;
    }

    renderFace() {
        const context = this.outputContext;
        const size = OUTPUT_SIZE;
        const state = this.state;
        context.setTransform(1, 0, 0, 1, 0, 0);
        context.clearRect(0, 0, size, size);
        if (!this.source) return null;

        const scale = this.baseScale * state.zoom;
        context.translate(size / 2 + state.offsetX, size * FACE_CENTER_Y + state.offsetY);
        context.rotate((state.rotate * Math.PI) / 180);
        context.scale(scale, scale);
        context.drawImage(this.source.image, -this.source.width / 2, -this.source.height / 2);
        context.setTransform(1, 0, 0, 1, 0, 0);

        const image = context.getImageData(0, 0, size, size);
        const data = image.data;
        const contrast = 1 + state.contrast;
        const brightness = state.brightness * 255;
        const saturation = 1 + state.saturation;
        const warmth = state.warmth * 60;
        const radiusX = state.width;
        const radiusY = FACE_RADIUS_Y;
        const feather = state.feather;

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
                r = luma + (r - luma) * saturation;
                g = luma + (g - luma) * saturation;
                b = luma + (b - luma) * saturation;

                const u = ((x + 0.5) / size - 0.5) / radiusX;
                const v = ((y + 0.5) / size - FACE_CENTER_Y) / radiusY;
                const distance = Math.sqrt(u * u + v * v);
                const edge = clamp((1 - distance) / feather, 0, 1);
                const mask = edge * edge * (3 - 2 * edge);

                data[i] = clamp(r, 0, 255);
                data[i + 1] = clamp(g, 0, 255);
                data[i + 2] = clamp(b, 0, 255);
                data[i + 3] = Math.round((data[i + 3] / 255) * mask * 255);
            }
        }
        context.putImageData(image, 0, 0);
        return image;
    }

    render() {
        const image = this.renderFace();
        const context = this.previewContext;
        const size = OUTPUT_SIZE;
        context.clearRect(0, 0, size, size);
        if (!image) return;

        const skin = this.averageSkin(image);
        context.fillStyle = `rgb(${skin.r}, ${skin.g}, ${skin.b})`;
        context.fillRect(0, 0, size, size);
        context.drawImage(this.output, 0, 0);

        context.save();
        context.strokeStyle = 'rgba(255, 255, 255, 0.85)';
        context.setLineDash([5, 4]);
        context.lineWidth = 1.2;
        context.beginPath();
        context.ellipse(size / 2, size * FACE_CENTER_Y, size * this.state.width, size * FACE_RADIUS_Y, 0, 0, Math.PI * 2);
        context.stroke();
        context.setLineDash([]);
        context.strokeStyle = 'rgba(79, 140, 255, 0.9)';
        const guide = (v, label) => {
            context.beginPath();
            context.moveTo(size * 0.2, size * v);
            context.lineTo(size * 0.8, size * v);
            context.stroke();
            context.fillStyle = 'rgba(79, 140, 255, 0.95)';
            context.font = '600 10px system-ui, sans-serif';
            context.fillText(label, size * 0.81, size * v + 3);
        };
        guide(0.45, 'eyes');
        guide(0.7, 'mouth');
        context.restore();
    }

    averageSkin(image) {
        const size = OUTPUT_SIZE;
        const data = image.data;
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
                    if (data[i + 3] < 200) continue;
                    r += data[i];
                    g += data[i + 1];
                    b += data[i + 2];
                    count++;
                }
            }
        }
        if (count === 0) return { r: 224, g: 172, b: 135 };
        return { r: Math.round(r / count), g: Math.round(g / count), b: Math.round(b / count) };
    }

    apply() {
        const image = this.renderFace();
        if (!image) return;
        const skin = this.averageSkin(image);
        const hex = '#' + [skin.r, skin.g, skin.b].map((c) => c.toString(16).padStart(2, '0')).join('');
        const dataUrl = this.output.toDataURL('image/png');
        this.onApply({
            rgba: new Uint8Array(image.data.buffer.slice(0)),
            width: OUTPUT_SIZE,
            height: OUTPUT_SIZE,
            dataUrl,
            skinHex: $('adj-match-skin').checked ? hex : null,
        });
        this.close();
    }
}

export async function decodeFaceDataUrl(dataUrl) {
    const image = new Image();
    image.src = dataUrl;
    await image.decode();
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = OUTPUT_SIZE;
    const context = canvas.getContext('2d', { willReadFrequently: true });
    context.drawImage(image, 0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
    const data = context.getImageData(0, 0, OUTPUT_SIZE, OUTPUT_SIZE);
    return { rgba: new Uint8Array(data.data.buffer.slice(0)), width: OUTPUT_SIZE, height: OUTPUT_SIZE };
}
