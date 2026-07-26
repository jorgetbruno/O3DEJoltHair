#include <Clients/JoltHairAllocator.h>

#include <AzCore/Memory/SystemAllocator.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Memory.h>

namespace JoltHair
{
    void* JoltHairAllocator::Allocate(size_t size)
    {
        return AZ::AllocatorInstance<AZ::SystemAllocator>::Get().allocate(size, 16);
    }

    void* JoltHairAllocator::Reallocate(void* block, [[maybe_unused]] size_t oldSize, size_t newSize)
    {
        if (block)
        {
            return AZ::AllocatorInstance<AZ::SystemAllocator>::Get().reallocate(block, newSize, 16);
        }
        return Allocate(newSize);
    }

    void JoltHairAllocator::Free(void* block)
    {
        if (block)
        {
            AZ::AllocatorInstance<AZ::SystemAllocator>::Get().deallocate(block);
        }
    }

    void* JoltHairAllocator::AlignedAllocate(size_t size, size_t alignment)
    {
        return AZ::AllocatorInstance<AZ::SystemAllocator>::Get().allocate(size, alignment);
    }

    void JoltHairAllocator::AlignedFree(void* block)
    {
        if (block)
        {
            AZ::AllocatorInstance<AZ::SystemAllocator>::Get().deallocate(block);
        }
    }

    void JoltHairAllocator::Install()
    {
        JPH::Allocate = &JoltHairAllocator::Allocate;
        JPH::Reallocate = &JoltHairAllocator::Reallocate;
        JPH::Free = &JoltHairAllocator::Free;
        JPH::AlignedAllocate = &JoltHairAllocator::AlignedAllocate;
        JPH::AlignedFree = &JoltHairAllocator::AlignedFree;
    }

    // Deliberately no Uninstall: Jolt allocations can outlive whatever installed the
    // hooks - a Ref<HairSettings> held past shutdown, say - and freeing through a null
    // pointer is exactly the crash this file exists to prevent. The hooks only forward
    // to AZ::SystemAllocator, which lives for the process.

} // namespace JoltHair
