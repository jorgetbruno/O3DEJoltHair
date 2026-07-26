# Hair needs Jolt's DirectX 12 compute backend, which exists only on Windows.
# The Vulkan backend is not wired up yet, so the gem builds to nothing elsewhere.
set(PAL_TRAIT_JOLTHAIR_SUPPORTED FALSE)
set(PAL_TRAIT_JOLTHAIR_TEST_SUPPORTED FALSE)
