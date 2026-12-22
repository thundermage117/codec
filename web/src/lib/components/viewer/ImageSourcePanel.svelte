<script lang="ts">
    import { appState } from '../../state.svelte.js';

    interface Props {
        activeTestImageIndex: number | null;
        /** Why the last image failed to load, or '' if it didn't. */
        loadError: string;
        onFile: (file: File) => void;
        onTestImage: (index: number) => void;
    }

    let { activeTestImageIndex, loadError, onFile, onTestImage }: Props = $props();

    const TEST_IMAGE_COUNT = 20; // Kodak dataset
    let testImagesOpen = $state(false);
    let fileInput: HTMLInputElement | undefined = $state();

    function onFileInput(e: Event) {
        const file = (e.target as HTMLInputElement).files?.[0];
        if (file) onFile(file);
        // Otherwise picking the same file again wouldn't fire a change event.
        (e.target as HTMLInputElement).value = '';
    }

    function openFilePicker() {
        fileInput?.click();
    }
</script>

<input type="file" id="fileInput" accept="image/*" bind:this={fileInput}
    disabled={!appState.wasmReady}
    onchange={onFileInput}
    style="display:none">
{#if !appState.wasmReady}
<div class="stats">
    <span id="status">{appState.status}</span>
</div>
{/if}

<button class="tool-btn" onclick={openFilePicker} disabled={!appState.wasmReady}
    title="Or drop an image file onto the viewer">
    <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.5"
        stroke-linecap="round" stroke-linejoin="round">
        <polyline points="16 16 12 12 8 16"></polyline>
        <line x1="12" y1="12" x2="12" y2="21"></line>
        <path d="M20.39 18.39A5 5 0 0 0 18 9h-1.26A8 8 0 1 0 3 16.3"></path>
    </svg>
    Use your own image
</button>
{#if loadError}
<p class="image-load-error" role="alert">{loadError}</p>
{/if}

<!-- Sample / built-in test images -->
<div class="test-images-section">
    <button
        class="test-images-toggle"
        class:has-active={activeTestImageIndex !== null}
        onclick={() => testImagesOpen = !testImagesOpen}
        disabled={!appState.wasmReady}
        aria-expanded={testImagesOpen}>
        <!-- Mini preview strip: 3 sample thumbnails -->
        <div class="test-images-preview-strip" aria-hidden="true">
            {#each [1, 8, 15] as n}
            <img src="/test-images/thumbs/{n}.webp" alt="" />
            {/each}
        </div>
        <span class="test-images-toggle-label" title="Photos from the Kodak test suite, a standard set for comparing image codecs">
            Sample Images
            {#if activeTestImageIndex !== null}
            <span class="test-images-active-dot"></span>
            {/if}
        </span>
        <span class="test-images-count">{TEST_IMAGE_COUNT}</span>
        <svg class="chevron" class:open={testImagesOpen} width="11" height="11" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">
            <polyline points="6 9 12 15 18 9"></polyline>
        </svg>
    </button>
    {#if testImagesOpen}
    <div class="test-images-panel">
        <div class="test-images-scroll">
            <div class="test-images-grid">
                {#each {length: TEST_IMAGE_COUNT} as _, i}
                <button
                    class="test-img-btn"
                    class:active={activeTestImageIndex === i} aria-pressed={activeTestImageIndex === i}
                    onclick={() => onTestImage(i)}
                    title="Kodak #{i}"
                    aria-label="Load Kodak test image {i}">
                    <img src="/test-images/thumbs/{i}.webp" alt="" loading="lazy" />
                    <span class="test-img-label">{i}</span>
                    {#if activeTestImageIndex === i}
                    <span class="test-img-active-check" aria-hidden="true">
                        <svg width="8" height="8" viewBox="0 0 12 12" fill="none" stroke="white" stroke-width="2.5" stroke-linecap="round" stroke-linejoin="round">
                            <polyline points="2 6 5 9 10 3"></polyline>
                        </svg>
                    </span>
                    {/if}
                </button>
                {/each}
            </div>
        </div>
        <p class="test-images-credit">Kodak Lossless True Color Image Suite</p>
    </div>
    {/if}
</div>
