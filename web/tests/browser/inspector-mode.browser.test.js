// The Block Inspector mounted inside the real app, driving the real WASM build.
import { describe, it, expect, beforeAll, beforeEach, afterEach } from 'vitest';
import { userEvent } from '@vitest/browser/context';
import { mount, unmount, tick } from 'svelte';
import App from '../../src/App.svelte';
import { appState, ViewMode } from '../../src/lib/state.svelte.js';
import { coeffEdit } from '../../src/lib/coeff-edit.svelte.js';
import { initSession } from '../../src/lib/wasm-bridge.js';
import { WIDTH, HEIGHT, loadRealWasm, loadTestImage } from './real-wasm.js';

let app;
let target;

beforeAll(async () => {
    await loadRealWasm();
    appState.originalImageData = await loadTestImage(3);
    appState.imgWidth = WIDTH;
    appState.imgHeight = HEIGHT;
    initSession();
}, 30000);

beforeEach(async () => {
    coeffEdit.reset();
    appState.quality = 30;
    appState.currentViewMode = ViewMode.RGB;
    appState.inspectedBlock = null;
    appState.appMode = 'inspector';
    target = document.createElement('div');
    document.body.appendChild(target);
    app = mount(App, { target });
    await tick();
});

afterEach(() => {
    unmount(app);
    target.remove();
});

// The marker around the inspected block is #ef4444; the photo has no such pixels.
function navigatorHasMarker() {
    const canvas = target.querySelector('#thumbnailCanvas');
    const { data } = canvas.getContext('2d').getImageData(0, 0, canvas.width, canvas.height);
    for (let i = 0; i < data.length; i += 4) {
        if (data[i] === 0xef && data[i + 1] === 0x44 && data[i + 2] === 0x44) return true;
    }
    return false;
}

describe('Block Inspector', () => {
    it('arrow keys adjust a focused slider instead of moving the block', async () => {
        const block = { ...appState.inspectedBlock };

        target.querySelector('#inspQualitySlider').focus();
        await userEvent.keyboard('{ArrowRight}');
        expect(appState.quality).toBe(31);

        target.querySelector('.coeff-keep input').focus();
        await userEvent.keyboard('{ArrowLeft}');
        expect(coeffEdit.keepFirst).toBe(63);

        expect(appState.inspectedBlock).toEqual(block);
    });

    it('arrow keys move the block when no control is focused', async () => {
        appState.inspectedBlock = { x: 5, y: 5 };
        await tick();
        await userEvent.keyboard('{ArrowRight}');
        expect(appState.inspectedBlock).toEqual({ x: 6, y: 5 });
    });

    it('keeps dropped coefficients when quality changes, but not for another block', async () => {
        coeffEdit.toggle(0);
        await tick();
        appState.quality = 80;
        await tick();
        expect(coeffEdit.dropped).toEqual([0]);
        expect(target.querySelector('#gridDequantized').children[0].classList.contains('cell-dropped')).toBe(true);

        appState.inspectedBlock = { x: 5, y: 5 };
        await tick();
        expect(coeffEdit.dropped).toEqual([]);
    });

    it('marks the block in the navigator on opening and after a quality change', async () => {
        expect(navigatorHasMarker()).toBe(true);
        appState.quality = 80;
        await tick();
        expect(navigatorHasMarker()).toBe(true);
    });
});
