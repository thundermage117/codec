import { appState } from './state.svelte.js';
import { initSession } from './wasm-bridge.js';

function loadImageElement(
    img: HTMLImageElement,
    originalCanvas: HTMLCanvasElement,
    processedCanvas: HTMLCanvasElement,
    onImageLoaded?: () => void,
    onError?: () => void
): void {
    img.onload = () => {
        let scale = 1.0;
        if (img.width > appState.maxDim || img.height > appState.maxDim) {
            scale = Math.min(appState.maxDim / img.width, appState.maxDim / img.height);
        }

        appState.imgWidth = Math.floor(img.width * scale);
        appState.imgHeight = Math.floor(img.height * scale);

        originalCanvas.width = appState.imgWidth;
        originalCanvas.height = appState.imgHeight;
        processedCanvas.width = appState.imgWidth;
        processedCanvas.height = appState.imgHeight;

        const ctx = originalCanvas.getContext('2d')!;
        ctx.drawImage(img, 0, 0, appState.imgWidth, appState.imgHeight);
        appState.originalImageData = ctx.getImageData(0, 0, appState.imgWidth, appState.imgHeight);

        // The old block may lie outside the new image; the inspector picks a new one.
        appState.inspectedBlock = null;

        initSession();

        if (onImageLoaded) onImageLoaded();
    };
    img.onerror = () => onError?.();
}

export function handleFileSelect(
    file: File,
    originalCanvas: HTMLCanvasElement,
    processedCanvas: HTMLCanvasElement,
    onImageLoaded?: () => void,
    onError?: () => void
): void {
    if (!file) return;
    const img = new Image();
    loadImageElement(img, originalCanvas, processedCanvas, onImageLoaded, onError);
    const url = URL.createObjectURL(file);
    // Fires after onload/onerror above, so the image has already been drawn.
    const release = () => URL.revokeObjectURL(url);
    img.addEventListener('load', release);
    img.addEventListener('error', release);
    img.src = url;
}

export function loadImageFromUrl(
    url: string,
    originalCanvas: HTMLCanvasElement,
    processedCanvas: HTMLCanvasElement,
    onImageLoaded?: () => void,
    onError?: () => void
): void {
    const img = new Image();
    loadImageElement(img, originalCanvas, processedCanvas, onImageLoaded, onError);
    img.src = url;
}
