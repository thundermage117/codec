import { describe, it, expect, vi, beforeEach, afterEach } from 'vitest';
import { handleFileSelect } from '../../src/lib/image-manager.js';
import { appState } from '../../src/lib/state.svelte.js';

// jsdom never loads images, so capture the element and fire its events by hand.
let img;

beforeEach(() => {
    URL.revokeObjectURL.mockClear();
    vi.stubGlobal('Image', function () {
        img = document.createElement('img');
        return img;
    });
});

afterEach(() => vi.unstubAllGlobals());

function select() {
    const onLoaded = vi.fn();
    const onError = vi.fn();
    const file = new File(['x'], 'x.png', { type: 'image/png' });
    handleFileSelect(file, document.createElement('canvas'), document.createElement('canvas'), onLoaded, onError);
    return { onLoaded, onError };
}

describe('handleFileSelect', () => {
    it('reports an undecodable file and releases its URL', () => {
        const { onLoaded, onError } = select();
        img.dispatchEvent(new Event('error'));
        expect(onError).toHaveBeenCalledOnce();
        expect(onLoaded).not.toHaveBeenCalled();
        expect(URL.revokeObjectURL).toHaveBeenCalledWith('blob:mock-url-12345');
    });

    it('releases the URL once the image has loaded', () => {
        const { onLoaded, onError } = select();
        expect(URL.revokeObjectURL).not.toHaveBeenCalled();
        img.dispatchEvent(new Event('load'));
        expect(onLoaded).toHaveBeenCalledOnce();
        expect(onError).not.toHaveBeenCalled();
        expect(URL.revokeObjectURL).toHaveBeenCalledWith('blob:mock-url-12345');
    });

    it('forgets the inspected block, which may lie outside the new image', () => {
        appState.inspectedBlock = { x: 95, y: 31 };
        select();
        img.dispatchEvent(new Event('load'));
        expect(appState.inspectedBlock).toBeNull();
    });
});
