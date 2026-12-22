// Helpers for browser tests that run the real WASM build instead of the mock.

export const WIDTH = 384;
export const HEIGHT = 256;

export function loadRealWasm() {
    return new Promise((resolve, reject) => {
        globalThis.Module = {
            locateFile: (file) => `/public/${file}`,
            onRuntimeInitialized: () => resolve(),
            onAbort: (reason) => reject(new Error(`WASM aborted: ${reason}`)),
        };
        const script = document.createElement('script');
        script.src = '/public/codec.js';
        script.onerror = () => reject(new Error('Failed to load /public/codec.js'));
        document.head.appendChild(script);
    });
}

export async function loadTestImage(index) {
    const blob = await (await fetch(`/public/test-images/${index}.png`)).blob();
    const bitmap = await createImageBitmap(blob);
    const canvas = document.createElement('canvas');
    canvas.width = WIDTH;
    canvas.height = HEIGHT;
    const ctx = canvas.getContext('2d');
    ctx.drawImage(bitmap, 0, 0, WIDTH, HEIGHT);
    return ctx.getImageData(0, 0, WIDTH, HEIGHT);
}
