import { FACE_VIEWS, FaceCapture, decodeFaceDataUrl } from './face-capture.js';

// v2: the base character model (CHAR-2) has new default colours and styles.
const STORAGE_CONFIG = 'character-designer.config.v2';
const STORAGE_FACE = 'character-designer.face.v1';
// Side views of the face scan (CHAR-3): { right, left } aligned pictures as data URLs.
const STORAGE_FACE_SIDES = 'character-designer.face-sides.v1';
// Landmark dots placed by hand in the face scan (CHAR-4): { front, right, left }, each
// [u, v, ...] or null.
const STORAGE_FACE_DOTS = 'character-designer.face-dots.v1';
// Head pictures of the face scan views (CHAR-5): { front, right, left } data URLs of each view
// zoomed out so the whole head and hair are on it, for the head outline and the hair.
const STORAGE_FACE_HEADS = 'character-designer.face-heads.v1';
const STORAGE_RETRO = 'character-designer.retro.v1';
// Height in pixels of the low resolution PS1 style render, scaled up with nearest filtering.
const RETRO_HEIGHT = 300;
const $ = (id) => document.getElementById(id);

const SKIN = ['#ffe0c4', '#f3c9a1', '#e0ac87', '#c68e5f', '#9c6549', '#7a4a2c', '#4f2f1c', '#9fd6a4', '#a9c4ff'];
const HAIR = ['#261c17', '#1f1611', '#46291a', '#7a4a28', '#b07a42', '#e3c174', '#f2ebdc', '#9a9aa2', '#b23a2e', '#d75fa8', '#4c7fe0', '#3cb39a'];
const EYES = ['#5c4634', '#3f6ea0', '#4f7a3a', '#6b4423', '#2a2421', '#7f93a4', '#8a5cc2', '#c9a227'];
const CLOTH = ['#a11d25', '#1f1d1f', '#573a35', '#e5484d', '#f08c2e', '#f2c94c', '#3fbf6f', '#1fa7a0', '#3f8cff', '#2f3f8f', '#8f5bd8', '#f472b6', '#f4f4f2', '#9aa0ab', '#4a5160', '#1e2028', '#8b5a3c'];

const DEFAULT_CONFIG = {
    height: 1.0,
    build: 1.0,
    headSize: 1.0,
    hair: 'short',
    facialHair: 'none',
    top: 'tshirt',
    bottom: 'pants',
    shoes: 'shoes',
    hat: 'none',
    accessories: { glasses: false, sunglasses: false, backpack: false, scarf: false, cape: false, belt: false, watch: false },
    skinColor: '#9c6549',
    hairColor: '#261c17',
    eyeColor: '#5c4634',
    topColor: '#a11d25',
    topSecondaryColor: '#b4b0b1',
    bottomColor: '#1f1d1f',
    shoeColor: '#573a35',
    hatColor: '#e5484d',
    hatSecondaryColor: '#f4f4f2',
    accessoryColor: '#1e2028',
    usePhotoFace: false,
};

const HAT_COLORS = {
    cap: ['#e5484d', '#f4f4f2'],
    beanie: ['#2f3f8f', '#f2c94c'],
    tophat: ['#1e2028', '#e5484d'],
    cowboy: ['#8b5a3c', '#1e2028'],
    wizard: ['#5b3fa8', '#f2c94c'],
    crown: ['#f2c94c', '#e5484d'],
    viking: ['#9aa0ab', '#8b5a3c'],
    party: ['#f472b6', '#f2c94c'],
};

const ICONS = {
    body: '<circle cx="12" cy="5" r="2.5"/><path d="M5 9h14M12 9v6M12 15l-3.5 6M12 15l3.5 6"/>',
    face: '<circle cx="12" cy="12" r="8.5"/><circle cx="9" cy="10.5" r="0.8"/><circle cx="15" cy="10.5" r="0.8"/><path d="M8.8 14.5c1.6 1.8 4.8 1.8 6.4 0"/>',
    hair: '<path d="M4 14c0-6 3.6-9.5 8-9.5S20 8 20 14"/><path d="M4 14c2-1 3.5-3.5 4-6 1.5 2.5 5 4 8.5 4 1.3 0 2.6.6 3.5 2"/>',
    top: '<path d="M8 3.5 3.5 6.5 5.5 11 7.5 10v10.5h9V10l2 1 2-4.5L16 3.5c-.8 1.6-2.2 2.5-4 2.5s-3.2-.9-4-2.5z"/>',
    bottom: '<path d="M6 3.5h12l1.5 17h-5L12 10l-2.5 10.5h-5z"/>',
    shoes: '<path d="M3 16.5V9h5c.5 2.5 2.5 4 5 4.5l5.5 1.2c1.5.3 2.5 1.2 2.5 2.3v.5H3z"/><path d="M3 19.5h18"/>',
    hat: '<path d="M3 17.5h18"/><path d="M6.5 17.5V9.5C6.5 7 9 5 12 5s5.5 2 5.5 4.5v8"/>',
    extras: '<circle cx="7" cy="13" r="3.5"/><circle cx="17" cy="13" r="3.5"/><path d="M10.5 13h3M3.5 13 2 9M20.5 13 22 9"/>',
};

const TABS = [
    { id: 'body', label: 'Body' },
    { id: 'face', label: 'Face' },
    { id: 'hair', label: 'Hair' },
    { id: 'top', label: 'Top' },
    { id: 'bottom', label: 'Bottom' },
    { id: 'shoes', label: 'Shoes' },
    { id: 'hat', label: 'Hat' },
    { id: 'extras', label: 'Extras' },
];

const OPTIONS = {
    facialHair: [['none', 'None'], ['mustache', 'Mustache'], ['goatee', 'Goatee'], ['beard', 'Beard']],
    hair: [['bald', 'Bald'], ['buzz', 'Buzz'], ['short', 'Short'], ['scan', 'From face scan']],
    top: [['none', 'None'], ['tshirt', 'Polo shirt'], ['longsleeve', 'Long sleeve'], ['tanktop', 'Tank top'], ['hoodie', 'Hoodie'], ['jacket', 'Jacket']],
    bottom: [['pants', 'Pants'], ['shorts', 'Shorts'], ['skirt', 'Skirt'], ['underwear', 'Underwear']],
    shoes: [['shoes', 'Shoes'], ['sneakers', 'Sneakers'], ['boots', 'Boots'], ['barefoot', 'Barefoot']],
    hat: [['none', 'None'], ['cap', 'Cap'], ['beanie', 'Beanie'], ['tophat', 'Top hat'], ['cowboy', 'Cowboy'], ['wizard', 'Wizard'], ['crown', 'Crown'], ['viking', 'Viking'], ['party', 'Party']],
    accessories: [['glasses', 'Glasses'], ['sunglasses', 'Sunglasses'], ['backpack', 'Backpack'], ['scarf', 'Scarf'], ['cape', 'Cape'], ['belt', 'Belt'], ['watch', 'Watch']],
};

const VIEW_PRESETS = {
    front: { yaw: 0.3, pitch: 0.1, distance: null, focus: 0.5 },
    side: { yaw: Math.PI / 2, pitch: 0.08, distance: null, focus: 0.5 },
    back: { yaw: Math.PI, pitch: 0.1, distance: null, focus: 0.5 },
    face: { yaw: 0.0, pitch: 0.04, distance: 1.25, focus: 0.92 },
};
const HALF_FOV_TAN = Math.tan(Math.PI / 12);
const MIN_DISTANCE = 0.7;

let config = loadConfig();
let faceDataUrls = loadFaceDataUrls();
let faceDots = loadFaceDots();
let faceHeadUrls = loadFaceHeadUrls();
// Decoded pictures of the applied face views (what the engine has outside the face dialog).
let appliedViews = { front: null, right: null, left: null };
let retro = localStorage.getItem(STORAGE_RETRO) !== 'off';
let activeTab = 'body';
let api = null;
let pushTimer = 0;

const camera = { yaw: 0.3, pitch: 0.1, distance: 4.2, focus: 0.5 };
const cameraTarget = { ...camera };

// The element the 3D canvas is in: the viewport, or the head preview of the face dialog.
function canvasHost() {
    return $('canvas').parentElement;
}

function viewportAspect() {
    const host = canvasHost();
    return Math.max(0.2, host.clientWidth / Math.max(1, host.clientHeight));
}

function loadFaceDataUrls() {
    let sides = {};
    try {
        sides = JSON.parse(localStorage.getItem(STORAGE_FACE_SIDES) || '{}') || {};
    } catch {
        localStorage.removeItem(STORAGE_FACE_SIDES);
    }
    return { front: localStorage.getItem(STORAGE_FACE), right: sides.right || null, left: sides.left || null };
}

function loadFaceHeadUrls() {
    try {
        const heads = JSON.parse(localStorage.getItem(STORAGE_FACE_HEADS) || '{}') || {};
        const url = (value) => (typeof value === 'string' && value.startsWith('data:image/') ? value : null);
        return { front: url(heads.front), right: url(heads.right), left: url(heads.left) };
    } catch {
        localStorage.removeItem(STORAGE_FACE_HEADS);
        return { front: null, right: null, left: null };
    }
}

function loadFaceDots() {
    try {
        const dots = JSON.parse(localStorage.getItem(STORAGE_FACE_DOTS) || '{}') || {};
        const valid = (values) => (Array.isArray(values) && values.every(Number.isFinite) ? values : null);
        return { front: valid(dots.front), right: valid(dots.right), left: valid(dots.left) };
    } catch {
        localStorage.removeItem(STORAGE_FACE_DOTS);
        return { front: null, right: null, left: null };
    }
}

function saveFaceDataUrls() {
    try {
        if (faceDataUrls.front) localStorage.setItem(STORAGE_FACE, faceDataUrls.front);
        else localStorage.removeItem(STORAGE_FACE);
        if (faceDataUrls.right || faceDataUrls.left) {
            localStorage.setItem(STORAGE_FACE_SIDES, JSON.stringify({ right: faceDataUrls.right, left: faceDataUrls.left }));
        } else {
            localStorage.removeItem(STORAGE_FACE_SIDES);
        }
        if (faceDots.front || faceDots.right || faceDots.left) {
            localStorage.setItem(STORAGE_FACE_DOTS, JSON.stringify(faceDots));
        } else {
            localStorage.removeItem(STORAGE_FACE_DOTS);
        }
        if (faceHeadUrls.front || faceHeadUrls.right || faceHeadUrls.left) {
            localStorage.setItem(STORAGE_FACE_HEADS, JSON.stringify(faceHeadUrls));
        } else {
            localStorage.removeItem(STORAGE_FACE_HEADS);
        }
    } catch {
        // Storage can be full or disabled; the face still works for this session.
    }
}

function hasFaceViews() {
    return FACE_VIEWS.some((view) => faceDataUrls[view.id]);
}

function fitDistance() {
    const scale = config.height;
    const halfHeight = 1.0 * scale;
    const halfWidth = 0.95 * scale;
    return Math.max(halfHeight, halfWidth / viewportAspect()) / HALF_FOV_TAN;
}

function loadConfig() {
    try {
        const stored = JSON.parse(localStorage.getItem(STORAGE_CONFIG) || 'null');
        if (stored && typeof stored === 'object') {
            return { ...structuredClone(DEFAULT_CONFIG), ...stored, accessories: { ...DEFAULT_CONFIG.accessories, ...(stored.accessories || {}) } };
        }
    } catch {
        localStorage.removeItem(STORAGE_CONFIG);
    }
    return structuredClone(DEFAULT_CONFIG);
}

function saveConfig() {
    try {
        localStorage.setItem(STORAGE_CONFIG, JSON.stringify(config));
    } catch {
    }
}

function pushConfig() {
    saveConfig();
    if (!api) return;
    cancelAnimationFrame(pushTimer);
    pushTimer = requestAnimationFrame(() => {
        api.setConfig(JSON.stringify(config));
        updateStats();
    });
}

function updateStats() {
    if (!api) return;
    $('stats').textContent = `${api.triangleCount().toLocaleString()} triangles · 21 joints · 1 material`;
}

function toast(message) {
    const element = $('toast');
    element.textContent = message;
    element.classList.add('show');
    clearTimeout(toast.timer);
    toast.timer = setTimeout(() => element.classList.remove('show'), 2600);
}

function el(tag, attributes = {}, children = []) {
    const element = document.createElement(tag);
    for (const [key, value] of Object.entries(attributes)) {
        if (key === 'class') element.className = value;
        else if (key === 'text') element.textContent = value;
        else if (key.startsWith('on')) element.addEventListener(key.slice(2), value);
        else element.setAttribute(key, value);
    }
    for (const child of children) element.append(child);
    return element;
}

function section(title, ...content) {
    return el('div', { class: 'section' }, [el('h3', { text: title }), ...content]);
}

function optionGroup(key, options, onPick) {
    const group = el('div', { class: 'options', role: 'group' });
    for (const [value, label] of options) {
        group.append(el('button', {
            class: 'option',
            'aria-pressed': String(config[key] === value),
            text: label,
            onclick: () => {
                config[key] = value;
                if (onPick) onPick(value);
                pushConfig();
                renderTab();
            },
        }));
    }
    return group;
}

function accessoryGroup() {
    const group = el('div', { class: 'options', role: 'group' });
    for (const [value, label] of OPTIONS.accessories) {
        group.append(el('button', {
            class: 'option',
            'aria-pressed': String(Boolean(config.accessories[value])),
            text: label,
            onclick: () => {
                config.accessories[value] = !config.accessories[value];
                if (value === 'glasses' && config.accessories.glasses) config.accessories.sunglasses = false;
                if (value === 'sunglasses' && config.accessories.sunglasses) config.accessories.glasses = false;
                pushConfig();
                renderTab();
            },
        }));
    }
    return group;
}

function swatchGroup(key, palette) {
    const group = el('div', { class: 'swatches', role: 'group' });
    const current = config[key].toLowerCase();
    for (const color of palette) {
        group.append(el('button', {
            class: 'swatch',
            style: `background:${color}`,
            title: color,
            'aria-label': `Color ${color}`,
            'aria-pressed': String(current === color.toLowerCase()),
            onclick: () => {
                config[key] = color;
                pushConfig();
                renderTab();
            },
        }));
    }
    const input = el('input', { type: 'color', value: config[key], 'aria-label': 'Custom color' });
    input.addEventListener('input', () => {
        config[key] = input.value;
        pushConfig();
    });
    input.addEventListener('change', () => renderTab());
    const custom = el('label', { class: 'custom-color', title: 'Custom color' }, [input]);
    if (!palette.some((color) => color.toLowerCase() === current)) {
        custom.style.boxShadow = '0 0 0 2px var(--accent)';
    }
    group.append(custom);
    return group;
}

function slider(label, key, min, max, step) {
    const output = el('output', { text: `${Math.round(config[key] * 100)}%` });
    const input = el('input', { type: 'range', min, max, step, value: config[key] });
    input.addEventListener('input', () => {
        config[key] = parseFloat(input.value);
        output.textContent = `${Math.round(config[key] * 100)}%`;
        pushConfig();
    });
    return el('label', { class: 'slider' }, [el('span', { text: label }), input, output]);
}

function faceCard() {
    const thumbs = el('div', { class: 'face-thumbs' });
    for (const view of FACE_VIEWS) {
        const thumb = el('div', { class: 'face-thumb', title: view.label });
        const url = config.usePhotoFace ? faceDataUrls[view.id] : null;
        if (url) {
            thumb.style.backgroundImage = `url(${url})`;
        } else {
            thumb.innerHTML = '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M4 8.5V7a2 2 0 0 1 2-2h2.2l1.4-2h4.8l1.4 2H18a2 2 0 0 1 2 2v1.5"/><rect x="4" y="8.5" width="16" height="11.5" rx="2"/><circle cx="12" cy="14" r="3.2"/></svg>';
        }
        thumbs.append(el('div', { class: 'face-thumb-item' }, [thumb, el('span', { text: view.label })]));
    }
    const scanned = config.usePhotoFace && hasFaceViews();
    const buttons = el('div', { class: 'row' }, [
        el('button', {
            class: 'primary small',
            text: scanned ? 'Edit face scan' : 'Scan my face',
            onclick: () => openFaceCapture(),
        }),
    ]);
    if (scanned) {
        buttons.append(el('button', {
            class: 'secondary small',
            text: 'Remove scan',
            onclick: () => {
                config.usePhotoFace = false;
                faceDataUrls = { front: null, right: null, left: null };
                faceDots = { front: null, right: null, left: null };
                faceHeadUrls = { front: null, right: null, left: null };
                appliedViews = { front: null, right: null, left: null };
                if (config.hair === 'scan') config.hair = 'short';
                saveFaceDataUrls();
                faceCapture.setSavedViews(appliedViews);
                if (api) api.clearFacePhoto();
                pushConfig();
                renderTab();
            },
        }));
    }
    return el('div', { class: 'face-card' }, [
        thumbs,
        el('p', { text: scanned
            ? 'Your face scan is on the head: the front picture is on the face, lined up with the model\'s eyes, mouth and chin and matched to the skin; it sets the width of the forehead, cheeks and jaw. Side views set the nose, brow, lips, chin and head length.'
            : 'Take or upload pictures of your face from the front and the sides (or a reference sheet). The head is shaped from them and the front picture is put on the face.' }),
        buttons,
    ]);
}

function renderTab() {
    const body = $('tab-body');
    const scroll = body.scrollTop;
    body.replaceChildren();

    switch (activeTab) {
    case 'body':
        body.append(
            section('Proportions',
                slider('Height', 'height', 0.8, 1.2, 0.01),
                slider('Build', 'build', 0.7, 1.4, 0.01),
                slider('Head size', 'headSize', 0.8, 1.3, 0.01)),
            section('Skin', swatchGroup('skinColor', SKIN)),
        );
        break;
    case 'face':
        body.append(
            section('Photo face', faceCard()),
            section('Eye color', swatchGroup('eyeColor', EYES)),
            section('Facial hair', optionGroup('facialHair', OPTIONS.facialHair)),
            el('p', { class: 'info', text: 'Facial hair uses the hair color. The eye color is not used with a photo face.' }),
        );
        break;
    case 'hair':
        body.append(
            section('Style', optionGroup('hair', OPTIONS.hair)),
            section('Color', swatchGroup('hairColor', HAIR)),
            el('p', { class: 'info', text: 'From face scan builds the hair from the outline of your head on the face scan pictures (take them against a plain wall). Bald, buzz and short are painted on the head.' }),
        );
        break;
    case 'top':
        body.append(
            section('Style', optionGroup('top', OPTIONS.top)),
            section('Color', swatchGroup('topColor', CLOTH)),
            section('Buttons / pocket / shirt underneath', swatchGroup('topSecondaryColor', CLOTH)),
        );
        break;
    case 'bottom':
        body.append(
            section('Style', optionGroup('bottom', OPTIONS.bottom)),
            section('Color', swatchGroup('bottomColor', CLOTH)),
        );
        break;
    case 'shoes':
        body.append(
            section('Style', optionGroup('shoes', OPTIONS.shoes)),
            section('Color', swatchGroup('shoeColor', CLOTH)),
        );
        break;
    case 'hat':
        body.append(
            section('Style', optionGroup('hat', OPTIONS.hat, (value) => {
                const colors = HAT_COLORS[value];
                if (colors) [config.hatColor, config.hatSecondaryColor] = colors;
            })),
            section('Color', swatchGroup('hatColor', CLOTH.concat(['#f2c94c']))),
            section('Detail color', swatchGroup('hatSecondaryColor', CLOTH)),
        );
        break;
    case 'extras': {
        const exportInfo = el('p', { class: 'info' });
        body.append(
            section('Accessories', accessoryGroup()),
            section('Accessory color', swatchGroup('accessoryColor', CLOTH)),
            section('Export', exportInfo),
        );
        exportInfo.innerHTML =
            'The <code>.glb</code> is a single skinned mesh in T-pose (Y-up, meters, facing +Z) with a 21-joint humanoid skeleton ' +
            '(<code>Hips</code>, <code>Spine</code>, <code>Chest</code>, <code>Neck</code>, <code>Head</code>, <code>Left/RightShoulder</code>, ' +
            '<code>UpperArm</code>, <code>LowerArm</code>, <code>Hand</code>, <code>UpperLeg</code>, <code>LowerLeg</code>, <code>Foot</code>, <code>Toes</code>) ' +
            'and one 1024×512 texture atlas. It imports into Unity (set the rig to Humanoid), Godot, Unreal and Blender.';
        break;
    }
    }
    body.scrollTop = scroll;
}

function renderTabs() {
    const tabs = $('tabs');
    tabs.replaceChildren();
    for (const tab of TABS) {
        const button = el('button', {
            class: 'tab',
            role: 'tab',
            'aria-selected': String(tab.id === activeTab),
            onclick: () => {
                activeTab = tab.id;
                renderTabs();
                $('tab-body').scrollTop = 0;
                renderTab();
                if (tab.id === 'face' || tab.id === 'hair' || tab.id === 'hat') setView('face');
                else if (cameraTarget.distance < fitDistance() * 0.6) setView('front');
            },
        });
        button.innerHTML = `<svg viewBox="0 0 24 24" aria-hidden="true">${ICONS[tab.id]}</svg>`;
        button.append(el('span', { text: tab.label }));
        tabs.append(button);
    }
}

function pick(list) {
    return list[Math.floor(Math.random() * list.length)];
}

function randomize() {
    const values = (key) => OPTIONS[key].map(([value]) => value);
    config.height = +(0.88 + Math.random() * 0.24).toFixed(2);
    config.build = +(0.8 + Math.random() * 0.45).toFixed(2);
    config.headSize = +(0.9 + Math.random() * 0.25).toFixed(2);
    // Hair from the face scan stays; the others are painted styles.
    if (config.hair !== 'scan') config.hair = pick(values('hair').filter((value) => value !== 'scan'));
    config.facialHair = Math.random() < 0.25 ? pick(['mustache', 'goatee', 'beard']) : 'none';
    config.top = pick(['tshirt', 'tshirt', 'longsleeve', 'tanktop', 'hoodie', 'jacket']);
    config.bottom = pick(['pants', 'pants', 'shorts', 'skirt']);
    config.shoes = pick(['shoes', 'sneakers', 'sneakers', 'boots', 'barefoot']);
    config.hat = Math.random() < 0.45 ? 'none' : pick(values('hat').slice(1));
    for (const [key] of OPTIONS.accessories) config.accessories[key] = Math.random() < 0.18;
    if (config.accessories.glasses && config.accessories.sunglasses) config.accessories.glasses = false;
    if (!config.usePhotoFace) config.skinColor = pick(SKIN.slice(0, 7));
    if (config.hair !== 'scan') config.hairColor = pick(HAIR);
    config.eyeColor = pick(EYES);
    config.topColor = pick(CLOTH);
    config.topSecondaryColor = pick(CLOTH);
    config.bottomColor = pick(CLOTH);
    config.shoeColor = pick(CLOTH);
    const hatColors = HAT_COLORS[config.hat];
    if (hatColors) [config.hatColor, config.hatSecondaryColor] = hatColors;
    config.accessoryColor = pick(CLOTH);
    pushConfig();
    renderTab();
}

function download(bytes, filename, type) {
    const blob = new Blob([bytes], { type });
    const url = URL.createObjectURL(blob);
    const link = el('a', { href: url, download: filename });
    document.body.append(link);
    link.click();
    link.remove();
    setTimeout(() => URL.revokeObjectURL(url), 5000);
}

function readExport(size) {
    const pointer = api.exportData();
    return Module.HEAPU8.slice(pointer, pointer + size);
}

function exportGlb() {
    if (!api) return;
    const size = api.exportGlb();
    if (!size) {
        toast('Export failed');
        return;
    }
    download(readExport(size), 'character.glb', 'model/gltf-binary');
    toast(`Exported character.glb (${Math.round(size / 1024)} KB)`);
}

function exportPng() {
    if (!api) return;
    const size = api.exportAtlasPng();
    if (!size) return;
    download(readExport(size), 'character_texture.png', 'image/png');
}

// Copies a picture ({ rgba, width, height } or null to clear) into the engine with `setter`.
function sendPicture(setter, engineView, picture) {
    if (!picture) {
        setter(engineView, 0, 0, 0);
        return;
    }
    const bytes = picture.width * picture.height * 4;
    const pointer = Module._malloc(bytes);
    Module.HEAPU8.set(picture.rgba.subarray(0, bytes), pointer);
    setter(engineView, pointer, picture.width, picture.height);
    Module._free(pointer);
}

// Sends the face views ({ front, right, left }, each { rgba, width, height, dots, head } or
// null; dots are the hand placed landmarks [u, v, ...] or null, head the head picture) to the engine, which scans them and
// rebuilds the head.
function sendFaceViews(views) {
    if (!api) return;
    for (const view of FACE_VIEWS) {
        const picture = views[view.id];
        sendFaceDots(view.engine, picture ? picture.dots : null);
        sendPicture(api.setFaceView, view.engine, picture);
        sendPicture(api.setHeadView, view.engine, picture ? picture.head : null);
    }
    api.updateFace();
    faceCapture.setDetected(readFaceShape().dots);
}

function sendFaceDots(engineView, dots) {
    if (!dots || !dots.length) {
        api.setFaceDots(engineView, 0, 0);
        return;
    }
    const values = new Float32Array(dots);
    const pointer = Module._malloc(values.byteLength);
    Module.HEAPU8.set(new Uint8Array(values.buffer), pointer);
    api.setFaceDots(engineView, pointer, values.length / 2);
    Module._free(pointer);
}

function readFaceShape() {
    const pointer = api.getFaceShape();
    const json = Module.UTF8ToString(pointer);
    Module._free(pointer);
    return JSON.parse(json);
}

// Readout of what the scan measured, shown under the 3D head in the face dialog.
function describeFaceScan(views) {
    const shape = readFaceShape();
    const percent = (value) => `${Math.round(value * 100)}%`;
    const millimetres = (value) => {
        const mm = Math.round(value * shape.unitMm);
        return `${mm > 0 ? '+' : mm < 0 ? '−' : '±'}${Math.abs(mm)} mm`;
    };
    const lines = [];
    if (views.front) {
        lines.push(`Front: forehead ${percent(shape.foreheadWidth / 0.97)}, cheeks ${percent(shape.cheekWidth)}, jaw ${percent(shape.jawWidth / 0.9)} wide.`);
    } else {
        lines.push('Add a front picture to put your face on the head.');
    }
    const sides = ['right', 'left'].filter((id) => views[id]).length;
    if (sides === 0) {
        lines.push('Add a side view to shape the nose, brow, lips, chin and head length.');
    } else if (shape.sideViews === 0) {
        lines.push('No face outline found in the side view. Mirror it so the face looks right, and put the eyes and mouth on the lines (or drag the dots onto the eye, nose, mouth and chin); a plain background works best.');
    } else {
        lines.push(`Side: nose ${percent(shape.noseDepth)}, brow ${millimetres(shape.browForward)}, lips ${millimetres(shape.lipForward)}, chin ${millimetres(shape.chinForward)}, head length ${percent(shape.headLength)}.`);
        if (shape.sideViews < sides) lines.push('The face outline was found in only one of the side views.');
    }
    const head = shape.head;
    if (head && head.hair) {
        const height = Math.round(Math.max(0, head.hairHeight) * shape.unitMm);
        lines.push(`Head outline found: the head and hair are built from it (hair up to ${height} mm above the head).`);
    } else if (head) {
        lines.push('Head outline found, but no hair on it: hair from the scan is left off.');
    } else if (views.front || sides > 0) {
        lines.push('No head outline found: for the hair and the head shape, take the pictures against a plain wall with the whole head in view.');
    }
    return lines.join(' ');
}

let faceDialogSkin = null;
let faceDialogHair = null;

// After a scan: hair found on the pictures becomes the hair style "From face scan" in its colour;
// without it the hair the dialog was opened with comes back. Returns true when the config changed.
function applyScannedHair() {
    const head = readFaceShape().head;
    const hair = head && head.hair ? { hair: 'scan', hairColor: head.hairColor } : faceDialogHair;
    if (!hair || (hair.hair === config.hair && hair.hairColor === config.hairColor)) return false;
    config.hair = hair.hair;
    config.hairColor = hair.hairColor;
    return true;
}

function moveCanvas(host) {
    const canvas = $('canvas');
    if (canvas.parentElement === host) return;
    host.prepend(canvas);
    applyCanvasSize();
}

// The head preview of the face dialog shows the side the selected view sees.
const FACE_PREVIEW_YAW = { front: 0, right: -1.25, left: 1.25 };
const FACE_PREVIEW_DISTANCE = 0.85;

function openFaceCapture() {
    faceDialogSkin = config.skinColor;
    faceDialogHair = { hair: config.hair, hairColor: config.hairColor };
    faceCapture.open('front');
    moveCanvas($('face-head-preview'));
    setView('face');
    cameraTarget.distance = FACE_PREVIEW_DISTANCE;
    Object.assign(camera, cameraTarget);
}

function closeFaceDialog() {
    moveCanvas($('viewport'));
    setView('face');
}

const faceCapture = new FaceCapture({
    onViewChange: (id) => {
        cameraTarget.yaw = FACE_PREVIEW_YAW[id];
        cameraTarget.pitch = 0.04;
    },
    onPreview: (views) => {
        if (!api) return;
        const skin = views.skinHex || faceDialogSkin;
        if (skin !== config.skinColor) {
            config.skinColor = skin;
            api.setConfig(JSON.stringify(config));
        }
        sendFaceViews(views);
        if (applyScannedHair()) api.setConfig(JSON.stringify(config));
        faceCapture.showScanResult(describeFaceScan(views));
    },
    onCancel: () => {
        config.skinColor = faceDialogSkin ?? config.skinColor;
        if (faceDialogHair) Object.assign(config, faceDialogHair);
        if (api) {
            api.setConfig(JSON.stringify(config));
            sendFaceViews(appliedViews);
        }
        faceCapture.setSavedViews(appliedViews);
        closeFaceDialog();
    },
    onApply: (views) => {
        for (const view of FACE_VIEWS) {
            const picture = views[view.id];
            faceDataUrls[view.id] = picture ? picture.dataUrl : null;
            faceDots[view.id] = picture ? picture.dots : null;
            faceHeadUrls[view.id] = picture && picture.head ? picture.head.dataUrl : null;
            appliedViews[view.id] = picture
                ? { rgba: picture.rgba, width: picture.width, height: picture.height, dots: picture.dots, head: picture.head }
                : null;
        }
        saveFaceDataUrls();
        config.usePhotoFace = hasFaceViews();
        if (views.skinHex) config.skinColor = views.skinHex;
        sendFaceViews(appliedViews);
        applyScannedHair();
        pushConfig();
        closeFaceDialog();
        activeTab = 'face';
        renderTabs();
        renderTab();
        toast(config.usePhotoFace ? 'Face scan applied' : 'Face scan removed');
    },
});

function setView(name) {
    const preset = VIEW_PRESETS[name];
    Object.assign(cameraTarget, preset);
    cameraTarget.distance = preset.distance ?? fitDistance();
    if (viewportAspect() < 0.8) cameraTarget.focus -= 0.06;
    if (name === 'face' && viewportAspect() < 0.8) cameraTarget.distance = preset.distance / viewportAspect() * 0.8;
}

function setupOrbit() {
    const canvas = $('canvas');
    const pointers = new Map();
    let pinch = null;
    const hint = $('view-hint');
    const hideHint = () => hint.classList.add('hidden');
    setTimeout(hideHint, 6000);

    canvas.addEventListener('pointerdown', (event) => {
        canvas.setPointerCapture(event.pointerId);
        pointers.set(event.pointerId, { x: event.clientX, y: event.clientY });
        canvas.classList.add('dragging');
        hideHint();
        if (pointers.size === 2) {
            const [a, b] = [...pointers.values()];
            pinch = { distance: Math.hypot(a.x - b.x, a.y - b.y), start: cameraTarget.distance };
        }
    });
    canvas.addEventListener('pointermove', (event) => {
        const previous = pointers.get(event.pointerId);
        if (!previous) return;
        const current = { x: event.clientX, y: event.clientY };
        pointers.set(event.pointerId, current);
        if (pointers.size === 2 && pinch) {
            const [a, b] = [...pointers.values()];
            const distance = Math.hypot(a.x - b.x, a.y - b.y);
            setDistance(pinch.start * (pinch.distance / Math.max(distance, 1)));
            return;
        }
        if (pointers.size === 1) {
            cameraTarget.yaw -= (current.x - previous.x) * 0.008;
            cameraTarget.pitch = Math.min(1.2, Math.max(-0.35, cameraTarget.pitch + (current.y - previous.y) * 0.006));
        }
    });
    const end = (event) => {
        pointers.delete(event.pointerId);
        if (pointers.size < 2) pinch = null;
        if (pointers.size === 0) canvas.classList.remove('dragging');
    };
    canvas.addEventListener('pointerup', end);
    canvas.addEventListener('pointercancel', end);
    canvas.addEventListener('wheel', (event) => {
        event.preventDefault();
        hideHint();
        setDistance(cameraTarget.distance * Math.exp(event.deltaY * 0.0012));
    }, { passive: false });

    for (const button of document.querySelectorAll('[data-view]')) {
        button.addEventListener('click', () => setView(button.dataset.view));
    }
    $('reset-view').addEventListener('click', () => setView('front'));
}

function setDistance(distance) {
    const full = fitDistance();
    cameraTarget.distance = Math.min(full * 1.8, Math.max(MIN_DISTANCE, distance));
    const t = (cameraTarget.distance - MIN_DISTANCE) / Math.max(0.1, full - MIN_DISTANCE);
    cameraTarget.focus = 0.9 - Math.min(1, Math.max(0, t)) * (0.9 - 0.5);
}

function cameraLoop() {
    const k = 0.18;
    let deltaYaw = cameraTarget.yaw - camera.yaw;
    camera.yaw += deltaYaw * k;
    camera.pitch += (cameraTarget.pitch - camera.pitch) * k;
    camera.distance += (cameraTarget.distance - camera.distance) * k;
    camera.focus += (cameraTarget.focus - camera.focus) * k;
    if (api) {
        const characterHeight = 1.75 * config.height;
        api.setCamera(camera.yaw, camera.pitch, camera.distance, camera.focus * characterHeight);
    }
    requestAnimationFrame(cameraLoop);
}

function applyCanvasSize() {
    const canvas = $('canvas');
    const host = canvasHost();
    const fullRatio = Math.min(window.devicePixelRatio || 1, 2);
    const ratio = retro ? Math.min(fullRatio, RETRO_HEIGHT / Math.max(1, host.clientHeight)) : fullRatio;
    canvas.classList.toggle('retro', retro);
    const width = Math.max(1, Math.round(host.clientWidth * ratio));
    const height = Math.max(1, Math.round(host.clientHeight * ratio));
    if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
    }
    if (api) api.resize(width, height);
}

function setupResize() {
    const observer = new ResizeObserver(() => applyCanvasSize());
    observer.observe($('viewport'));
    observer.observe($('face-head-preview'));
    window.addEventListener('orientationchange', () => setTimeout(applyCanvasSize, 250));
    return applyCanvasSize;
}

async function onEngineReady(applySize) {
    api = {
        setConfig: Module.cwrap('cd_set_config', 'number', ['string']),
        setFaceView: Module.cwrap('cd_set_face_view', null, ['number', 'number', 'number', 'number']),
        setHeadView: Module.cwrap('cd_set_head_view', null, ['number', 'number', 'number', 'number']),
        setFaceDots: Module.cwrap('cd_set_face_dots', null, ['number', 'number', 'number']),
        updateFace: Module.cwrap('cd_update_face', null, []),
        getFaceShape: Module.cwrap('cd_get_face_shape', 'number', []),
        clearFacePhoto: Module.cwrap('cd_clear_face_photo', null, []),
        setCamera: Module.cwrap('cd_set_camera', null, ['number', 'number', 'number', 'number']),
        resize: Module.cwrap('cd_resize', null, ['number', 'number']),
        setRetro: Module.cwrap('cd_set_retro', null, ['number']),
        exportGlb: Module.cwrap('cd_export_glb', 'number', []),
        exportAtlasPng: Module.cwrap('cd_export_atlas_png', 'number', []),
        exportData: Module.cwrap('cd_export_data', 'number', []),
        triangleCount: Module.cwrap('cd_triangle_count', 'number', []),
    };
    window.characterDesigner = { api, getConfig: () => structuredClone(config), openFaceCapture, faceCapture, readFaceShape };
    api.setRetro(retro ? 1 : 0);
    applySize();
    api.setConfig(JSON.stringify(config));
    if (config.usePhotoFace && hasFaceViews()) {
        try {
            for (const view of FACE_VIEWS) {
                const url = faceDataUrls[view.id];
                const head = url && faceHeadUrls[view.id] ? await decodeFaceDataUrl(faceHeadUrls[view.id], true) : null;
                appliedViews[view.id] = url ? { ...(await decodeFaceDataUrl(url)), dots: faceDots[view.id], head } : null;
            }
            faceCapture.setSavedViews(appliedViews);
            sendFaceViews(appliedViews);
        } catch {
            config.usePhotoFace = false;
            appliedViews = { front: null, right: null, left: null };
        }
    }
    updateStats();
    setView('front');
    Object.assign(camera, cameraTarget);
    $('loading').classList.add('done');
}

function start() {
    renderTabs();
    renderTab();
    setupOrbit();
    const applySize = setupResize();
    applySize();

    const retroToggle = $('retro-toggle');
    retroToggle.setAttribute('aria-pressed', String(retro));
    retroToggle.addEventListener('click', () => {
        retro = !retro;
        retroToggle.setAttribute('aria-pressed', String(retro));
        try {
            localStorage.setItem(STORAGE_RETRO, retro ? 'on' : 'off');
        } catch {
            // Storage can be full or disabled; the toggle still works for this session.
        }
        if (api) api.setRetro(retro ? 1 : 0);
        applySize();
    });

    $('randomize').addEventListener('click', randomize);
    $('export-glb').addEventListener('click', exportGlb);
    $('export-png').addEventListener('click', exportPng);

    const canvas = $('canvas');
    canvas.addEventListener('webglcontextlost', (event) => {
        event.preventDefault();
        $('loading-text').textContent = 'The graphics context was lost. Reload the page to continue.';
        $('loading').classList.remove('done');
    });

    window.Module = {
        canvas,
        arguments: [],
        preRun: [(module) => {
            const env = (module && module.ENV) || window.Module.ENV;
            if (env) env.SDL_EMSCRIPTEN_KEYBOARD_ELEMENT = '#canvas';
        }],
        print: (text) => console.log(text),
        printErr: (text) => console.warn(text),
        setStatus: (text) => {
            if (text) $('loading-text').textContent = text.replace(/\(\d+\/\d+\)/, '').trim() || 'Loading…';
        },
        onEngineReady: () => onEngineReady(applySize),
        onAbort: () => {
            $('loading-text').textContent = 'The engine failed to start. Your browser needs WebGL 2 support.';
            $('loading').classList.remove('done');
        },
    };

    const script = document.createElement('script');
    script.src = 'engine.js';
    script.async = true;
    script.onerror = () => {
        $('loading-text').textContent = 'Could not load engine.js';
    };
    document.body.append(script);
    requestAnimationFrame(cameraLoop);
}

start();
