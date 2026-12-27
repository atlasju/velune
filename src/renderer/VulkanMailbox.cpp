#include "VulkanMailbox.h"

#include <QDebug>
#include <QQuickWindow>
#include <QSGTexture>
#include <rhi/qrhi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include <unistd.h>

namespace {
constexpr auto memoryHandle = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
constexpr auto semaphoreHandle = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
constexpr auto sharedLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr VkImageUsageFlags imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
    | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
constexpr std::size_t slotCount = 3;

bool succeeded(VkResult result, const char *operation)
{
    if (result == VK_SUCCESS)
        return true;
    qWarning() << "Vulkan video mailbox could not" << operation << "(VkResult" << result << ')';
    return false;
}

template<typename T>
T deviceProc(VkDevice device, const char *name)
{
    return reinterpret_cast<T>(vkGetDeviceProcAddr(device, name));
}

template<typename T>
T sceneGraphResource(QQuickWindow *window, QSGRendererInterface::Resource name)
{
    const auto *value = static_cast<const T *>(window->rendererInterface()->getResource(window, name));
    return value ? *value : T{};
}

struct Fd {
    Fd() = default;
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    ~Fd()
    {
        if (value >= 0)
            close(value);
    }

    int value = -1;
};

struct DeviceIds {
    std::array<uint8_t, VK_UUID_SIZE> device;
    std::array<uint8_t, VK_UUID_SIZE> driver;

    bool operator==(const DeviceIds &) const = default;
};

DeviceIds deviceIds(VkPhysicalDevice device)
{
    VkPhysicalDeviceIDProperties ids{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &ids};
    vkGetPhysicalDeviceProperties2(device, &properties);
    DeviceIds result;
    std::memcpy(result.device.data(), ids.deviceUUID, result.device.size());
    std::memcpy(result.driver.data(), ids.driverUUID, result.driver.size());
    return result;
}

bool supportsExternalSemaphores(VkPhysicalDevice physical)
{
    VkPhysicalDeviceExternalSemaphoreInfo info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO};
    info.handleType = semaphoreHandle;
    VkExternalSemaphoreProperties properties{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
    vkGetPhysicalDeviceExternalSemaphoreProperties(physical, &info, &properties);
    constexpr VkExternalSemaphoreFeatureFlags required = VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT
        | VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT;
    return (properties.externalSemaphoreFeatures & required) == required;
}

QRhiTexture::Format textureFormat(VkFormat format)
{
    switch (format) {
    case VK_FORMAT_R8G8B8A8_UNORM:
        return QRhiTexture::RGBA8;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
        return QRhiTexture::RGB10A2;
    case VK_FORMAT_R16G16B16A16_SFLOAT:
        return QRhiTexture::RGBA16F;
    default:
        return QRhiTexture::UnknownFormat;
    }
}

bool supportsExternalImage(VkPhysicalDevice physical, QSize size, VkFormat format)
{
    if (size.isEmpty() || textureFormat(format) == QRhiTexture::UnknownFormat)
        return false;

    VkFormatProperties formatProperties{};
    vkGetPhysicalDeviceFormatProperties(physical, format, &formatProperties);
    if (!(formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
        return false;

    VkPhysicalDeviceExternalImageFormatInfo external{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO};
    external.handleType = memoryHandle;
    VkPhysicalDeviceImageFormatInfo2 info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, &external};
    info.format = format;
    info.type = VK_IMAGE_TYPE_2D;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = imageUsage;

    VkExternalImageFormatProperties capabilities{VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
    VkImageFormatProperties2 properties{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, &capabilities};
    if (vkGetPhysicalDeviceImageFormatProperties2(physical, &info, &properties) != VK_SUCCESS)
        return false;

    constexpr VkExternalMemoryFeatureFlags required = VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT
        | VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT;
    const auto features = capabilities.externalMemoryProperties.externalMemoryFeatures;
    const auto extent = properties.imageFormatProperties.maxExtent;
    return (features & required) == required && uint32_t(size.width()) <= extent.width
        && uint32_t(size.height()) <= extent.height;
}

struct Slot {
    enum class State { Free, InFlight, Returned };
    enum Semaphore { Ready, Returned, SemaphoreCount };

    QSize size;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkDeviceSize allocationSize = 0;
    uint32_t memoryTypeIndex = 0;
    Fd memoryFd;
    std::array<Fd, SemaphoreCount> semaphoreFds;
    State state = State::Free; // Guarded by the mailbox mutex.
    std::atomic_bool retired = false;
};

struct VulkanImage {
    explicit VulkanImage(VkDevice handle) : device(handle) {}

    ~VulkanImage()
    {
        for (VkSemaphore semaphore : semaphores) {
            if (semaphore)
                vkDestroySemaphore(device, semaphore, nullptr);
        }
        if (image)
            vkDestroyImage(device, image, nullptr);
        if (memory)
            vkFreeMemory(device, memory, nullptr);
    }

    bool createImage(const Slot &slot)
    {
        VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        external.handleTypes = memoryHandle;
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = slot.format;
        info.extent = {uint32_t(slot.size.width()), uint32_t(slot.size.height()), 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = imageUsage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        return succeeded(vkCreateImage(device, &info, nullptr, &image), "create the shared image");
    }

    bool allocateMemory(const Slot &slot, void *memoryInfo)
    {
        // Vulkan-to-Vulkan OPAQUE_FD imports use the same dedicated allocation
        // parameters, image create parameters and memory type as the exporter.
        VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, memoryInfo};
        dedicated.image = image;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &dedicated};
        allocation.allocationSize = slot.allocationSize;
        allocation.memoryTypeIndex = slot.memoryTypeIndex;
        return succeeded(vkAllocateMemory(device, &allocation, nullptr, &memory), "allocate shared image memory");
    }

    bool bindMemory()
    {
        return succeeded(vkBindImageMemory(device, image, memory, 0), "bind shared image memory");
    }

    VkDevice device;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    std::array<VkSemaphore, Slot::SemaphoreCount> semaphores{};
};

struct ProducerImage {
    explicit ProducerImage(VkDevice device) : vk(device) {}

    bool create(pl_vulkan producer, QSize size, VkFormat format)
    {
        const auto exportMemory = deviceProc<PFN_vkGetMemoryFdKHR>(vk.device, "vkGetMemoryFdKHR");
        const auto exportSemaphore = deviceProc<PFN_vkGetSemaphoreFdKHR>(vk.device, "vkGetSemaphoreFdKHR");
        if (!exportMemory || !exportSemaphore)
            return false;

        slot->size = size;
        slot->format = format;
        if (!vk.createImage(*slot))
            return false;

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(vk.device, vk.image, &requirements);
        if (!requirements.memoryTypeBits)
            return false;
        slot->allocationSize = requirements.size;
        slot->memoryTypeIndex = std::countr_zero(requirements.memoryTypeBits);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(producer->phys_device, &properties);
        for (uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
            if ((requirements.memoryTypeBits & (1u << index))
                && (properties.memoryTypes[index].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
                slot->memoryTypeIndex = index;
                break;
            }
        }

        VkExportMemoryAllocateInfo memory{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
        memory.handleTypes = memoryHandle;
        if (!vk.allocateMemory(*slot, &memory) || !vk.bindMemory())
            return false;

        VkMemoryGetFdInfoKHR getMemoryFd{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR};
        getMemoryFd.memory = vk.memory;
        getMemoryFd.handleType = memoryHandle;
        if (!succeeded(exportMemory(vk.device, &getMemoryFd, &slot->memoryFd.value), "export the image"))
            return false;

        VkExportSemaphoreCreateInfo external{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
        external.handleTypes = semaphoreHandle;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &external};
        for (std::size_t index = 0; index < vk.semaphores.size(); ++index) {
            auto &semaphore = vk.semaphores[index];
            if (!succeeded(vkCreateSemaphore(vk.device, &info, nullptr, &semaphore), "create a shared semaphore"))
                return false;
            VkSemaphoreGetFdInfoKHR fd{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR};
            fd.semaphore = semaphore;
            fd.handleType = semaphoreHandle;
            if (!succeeded(exportSemaphore(vk.device, &fd, &slot->semaphoreFds[index].value), "export a semaphore"))
                return false;
        }

        struct pl_vulkan_wrap_params params{};
        params.image = vk.image;
        params.width = size.width();
        params.height = size.height();
        params.format = format;
        params.usage = imageUsage;
        texture = pl_vulkan_wrap(producer->gpu, &params);
        return texture && texture->params.renderable;
    }

    VulkanImage vk;
    std::shared_ptr<Slot> slot = std::make_shared<Slot>();
    pl_tex texture = nullptr;
    bool held = true;
    bool initial = true;
};

struct ConsumerImage {
    ConsumerImage(VkDevice device, std::shared_ptr<Slot> shared) : vk(device), slot(std::move(shared)) {}

    ~ConsumerImage()
    {
        texture.reset();
        if (pool)
            vkDestroyCommandPool(vk.device, pool, nullptr);
        if (retiredFence)
            vkDestroyFence(vk.device, retiredFence, nullptr);
    }

    bool importSemaphores(PFN_vkImportSemaphoreFdKHR importSemaphore)
    {
        VkSemaphoreCreateInfo create{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (std::size_t index = 0; index < vk.semaphores.size(); ++index) {
            auto &semaphore = vk.semaphores[index];
            if (!succeeded(vkCreateSemaphore(vk.device, &create, nullptr, &semaphore), "create an import semaphore"))
                return false;
            auto &fd = slot->semaphoreFds[index];
            VkImportSemaphoreFdInfoKHR info{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
            info.semaphore = semaphore;
            info.handleType = semaphoreHandle;
            info.fd = fd.value;
            if (!succeeded(importSemaphore(vk.device, &info), "import a semaphore"))
                return false;
            fd.value = -1;
        }
        return true;
    }

    bool createTexture(QQuickWindow *window, uint32_t queueFamily)
    {
        if (texture)
            return true;
        if (!vk.createImage(*slot))
            return false;

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(vk.device, vk.image, &requirements);
        if (requirements.size != slot->allocationSize || !(requirements.memoryTypeBits & (1u << slot->memoryTypeIndex)))
            return false;

        VkImportMemoryFdInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR};
        import.handleType = memoryHandle;
        import.fd = slot->memoryFd.value;
        if (!vk.allocateMemory(*slot, &import))
            return false;
        slot->memoryFd.value = -1;
        if (!vk.bindMemory() || !recordBarriers(queueFamily))
            return false;

        // Qt's native image helper assumes RGBA8. Supplying the QRhi format
        // also lets Qt create a view for packed 10-bit and half-float frames.
        QRhi *rhi = window->rhi();
        const auto format = textureFormat(slot->format);
        if (!rhi || !rhi->isTextureFormatSupported(format))
            return false;
        std::unique_ptr<QRhiTexture> native(rhi->newTexture(format, slot->size));
        if (!native || !native->createFrom({quint64(vk.image), sharedLayout}))
            return false;
        texture.reset(window->createTextureFromRhiTexture(native.get()));
        if (!texture)
            return false;
        native.release(); // The QSGTexture owns the QRhi wrapper.
        return true;
    }

    bool recordBarriers(uint32_t family)
    {
        VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        create.queueFamilyIndex = family;
        if (!succeeded(vkCreateCommandPool(vk.device, &create, nullptr, &pool), "create an image command pool"))
            return false;

        std::array<VkCommandBuffer, 2> commands{};
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = uint32_t(commands.size());
        if (!succeeded(vkAllocateCommandBuffers(vk.device, &allocation, commands.data()), "allocate image barriers"))
            return false;
        acquire = commands[0];
        release = commands[1];

        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.oldLayout = sharedLayout;
        barrier.newLayout = sharedLayout;
        barrier.image = vk.image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
        barrier.dstQueueFamilyIndex = family;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        if (!succeeded(vkBeginCommandBuffer(acquire, &begin), "begin the acquire barrier"))
            return false;
        vkCmdPipelineBarrier(acquire, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
        if (!succeeded(vkEndCommandBuffer(acquire), "end the acquire barrier"))
            return false;

        std::swap(barrier.srcQueueFamilyIndex, barrier.dstQueueFamilyIndex);
        std::swap(barrier.srcAccessMask, barrier.dstAccessMask);
        if (!succeeded(vkBeginCommandBuffer(release, &begin), "begin the release barrier"))
            return false;
        vkCmdPipelineBarrier(release, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &barrier);
        return succeeded(vkEndCommandBuffer(release), "end the release barrier");
    }

    bool submit(VkQueue queue, bool waitReady, bool signalReturned, VkCommandBuffer command)
    {
        constexpr VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        if (waitReady) {
            submit.waitSemaphoreCount = 1;
            submit.pWaitSemaphores = &vk.semaphores[Slot::Ready];
            submit.pWaitDstStageMask = &waitStage;
        }
        if (signalReturned) {
            submit.signalSemaphoreCount = 1;
            submit.pSignalSemaphores = &vk.semaphores[Slot::Returned];
        }
        if (command) {
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &command;
        }
        return succeeded(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE), "submit an image handoff");
    }

    VulkanImage vk;
    std::shared_ptr<Slot> slot;
    std::unique_ptr<QSGTexture> texture;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer acquire = VK_NULL_HANDLE;
    VkCommandBuffer release = VK_NULL_HANDLE;
    VkFence retiredFence = VK_NULL_HANDLE;
};
}

struct VulkanMailbox::Data {
    Data()
    {
        pending.reserve(slotCount);
        consume.reserve(slotCount);
    }

    void retireProducerImages()
    {
        if (!producer)
            return;

        bool needsFinish = false;
        for (auto &image : producerImages) {
            if (!image)
                continue;
            image->slot->retired = true;
            pl_tex_destroy(producer->gpu, &image->texture);
            needsFinish = true;
        }
        if (needsFinish)
            pl_gpu_finish(producer->gpu);
        for (auto &image : producerImages)
            image.reset();
        target = nullptr;
    }

    ConsumerImage *consumerImage(const std::shared_ptr<Slot> &slot)
    {
        const auto found = std::find_if(consumerImages.begin(), consumerImages.end(),
                                        [&](const auto &image) { return image->slot == slot; });
        if (found != consumerImages.end())
            return found->get();

        auto image = std::make_unique<ConsumerImage>(consumerDevice, slot);
        if (!image->importSemaphores(importSemaphore))
            return nullptr;
        return consumerImages.emplace_back(std::move(image)).get();
    }

    void collectRetiredImages(const Slot *next)
    {
        std::erase_if(consumerImages, [&](const auto &image) {
            if (image.get() == displayed || image->slot.get() == next || !image->slot->retired)
                return false;

            // The scene used to hold a borrowed texture. Wait asynchronously for
            // any previous draws before freeing that texture and the imported image.
            if (!image->retiredFence) {
                VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
                if (succeeded(vkCreateFence(consumerDevice, &info, nullptr, &image->retiredFence),
                              "create a retirement fence")
                    && !succeeded(vkQueueSubmit(consumerQueue, 0, nullptr, image->retiredFence),
                                  "retire a shared image")) {
                    vkDestroyFence(consumerDevice, std::exchange(image->retiredFence, VK_NULL_HANDLE), nullptr);
                }
                return false;
            }
            return vkGetFenceStatus(consumerDevice, image->retiredFence) == VK_SUCCESS;
        });
    }

    void failConsumer()
    {
        const std::lock_guard lock(mutex);
        failed = true;
    }

    void returnSlot(ConsumerImage &image)
    {
        const std::lock_guard lock(mutex);
        image.slot->state = Slot::State::Returned;
    }

    // Slot state and the queue of published slots are shared by the two threads.
    mutable std::mutex mutex;
    std::vector<std::shared_ptr<Slot>> pending;
    DeviceIds consumerIds{};
    uint64_t epoch = 0;
    bool attached = false;
    bool failed = false;

    // Only the producer thread touches these objects.
    pl_vulkan producer = nullptr;
    QSize producerSize;
    VkFormat producerFormat = VK_FORMAT_UNDEFINED;
    uint64_t producerEpoch = 0;
    bool producerFailed = false;
    std::array<std::unique_ptr<ProducerImage>, slotCount> producerImages;
    ProducerImage *target = nullptr;

    // Only the Qt render thread touches these objects.
    QQuickWindow *window = nullptr;
    VkDevice consumerDevice = VK_NULL_HANDLE;
    VkQueue consumerQueue = VK_NULL_HANDLE;
    uint32_t consumerFamily = 0;
    PFN_vkImportSemaphoreFdKHR importSemaphore = nullptr;
    std::vector<std::unique_ptr<ConsumerImage>> consumerImages;
    std::vector<std::shared_ptr<Slot>> consume;
    ConsumerImage *displayed = nullptr;
};

VulkanMailbox::VulkanMailbox() : m_data(std::make_unique<Data>()) {}

VulkanMailbox::~VulkanMailbox()
{
    Q_ASSERT(!m_data->producer && !m_data->window);
}

VulkanMailbox::Target VulkanMailbox::beginFrame(pl_vulkan producer, QSize size, VkFormat format)
{
    using Status = Target::Status;
    auto &d = *m_data;
    if (!producer || d.target)
        return {Status::Unavailable};

    uint64_t epoch;
    DeviceIds ids;
    {
        const std::lock_guard lock(d.mutex);
        if (d.failed)
            return {Status::Unavailable};
        if (!d.attached)
            return {Status::Busy};
        epoch = d.epoch;
        ids = d.consumerIds;
    }

    if (producer != d.producer || size != d.producerSize || format != d.producerFormat || epoch != d.producerEpoch) {
        d.retireProducerImages();
        d.producer = producer;
        d.producerSize = size;
        d.producerFormat = format;
        d.producerEpoch = epoch;
        d.producerFailed = producer->queue_graphics.index != producer->queue_compute.index
            || producer->queue_graphics.index != producer->queue_transfer.index
            || deviceIds(producer->phys_device) != ids || !supportsExternalImage(producer->phys_device, size, format);
    }
    if (d.producerFailed)
        return {Status::Unavailable};

    bool waitReturned = false;
    {
        const std::lock_guard lock(d.mutex);
        if (!d.attached || d.epoch != epoch)
            return {Status::Busy};
        if (d.failed)
            return {Status::Unavailable};
        for (auto &image : d.producerImages) {
            if (!image)
                continue;
            if (image->slot->state == Slot::State::Free || image->slot->state == Slot::State::Returned) {
                waitReturned = image->slot->state == Slot::State::Returned;
                image->slot->state = Slot::State::InFlight;
                d.target = image.get();
                break;
            }
        }
    }

    if (!d.target) {
        const auto empty = std::find(d.producerImages.begin(), d.producerImages.end(), nullptr);
        if (empty == d.producerImages.end())
            return {Status::Busy};
        auto image = std::make_unique<ProducerImage>(producer->device);
        if (!image->create(producer, size, format)) {
            pl_tex_destroy(producer->gpu, &image->texture);
            d.producerFailed = true;
            return {Status::Unavailable};
        }
        image->slot->state = Slot::State::InFlight;
        d.target = ((*empty) = std::move(image)).get();
    }

    auto &image = *d.target;
    if (image.held) {
        struct pl_vulkan_release_params release{};
        release.tex = image.texture;
        release.layout = image.initial ? VK_IMAGE_LAYOUT_UNDEFINED : sharedLayout;
        release.qf = image.initial ? VK_QUEUE_FAMILY_IGNORED : VK_QUEUE_FAMILY_EXTERNAL;
        if (waitReturned)
            release.semaphore.sem = image.vk.semaphores[Slot::Returned];
        pl_vulkan_release_ex(producer->gpu, &release);
        image.initial = false;
        image.held = false;
    }
    return {Status::Ready, image.texture};
}

bool VulkanMailbox::submitFrame()
{
    auto &d = *m_data;
    auto *target = std::exchange(d.target, nullptr);
    if (!target)
        return false;

    struct pl_vulkan_hold_params hold{};
    hold.tex = target->texture;
    hold.layout = sharedLayout;
    hold.qf = VK_QUEUE_FAMILY_EXTERNAL;
    hold.semaphore.sem = target->vk.semaphores[Slot::Ready];
    if (!pl_vulkan_hold_ex(d.producer->gpu, &hold)) {
        d.producerFailed = true;
        return false;
    }
    target->held = true;
    pl_gpu_flush(d.producer->gpu);
    if (pl_gpu_is_failed(d.producer->gpu)) {
        d.producerFailed = true;
        return false;
    }

    // Publish only after the producer signal has been submitted. The Qt queue
    // can then wait on it without depending on a future producer API call.
    const std::lock_guard lock(d.mutex);
    if (d.attached && d.epoch == d.producerEpoch && !d.failed) {
        std::erase_if(d.pending, [](const auto &slot) { return slot->retired.load(); });
        d.pending.push_back(target->slot);
    }
    return true;
}

void VulkanMailbox::cancelFrame()
{
    auto &d = *m_data;
    if (auto *target = std::exchange(d.target, nullptr)) {
        const std::lock_guard lock(d.mutex);
        target->slot->state = Slot::State::Free;
    }
}

void VulkanMailbox::resetProducer()
{
    m_data->retireProducerImages();
    m_data->producer = nullptr;
}

bool VulkanMailbox::attachConsumer(QQuickWindow *window)
{
    auto &d = *m_data;
    if (d.window)
        return d.window == window && !consumerFailed();
    if (!window || window->rendererInterface()->graphicsApi() != QSGRendererInterface::Vulkan)
        return false;

    using R = QSGRendererInterface;
    const auto physical = sceneGraphResource<VkPhysicalDevice>(window, R::PhysicalDeviceResource);
    const auto device = sceneGraphResource<VkDevice>(window, R::DeviceResource);
    const auto queue = sceneGraphResource<VkQueue>(window, R::CommandQueueResource);
    if (!physical || !device || !queue || !supportsExternalSemaphores(physical))
        return false;
    const auto importSemaphore = deviceProc<PFN_vkImportSemaphoreFdKHR>(device, "vkImportSemaphoreFdKHR");
    if (!importSemaphore || !deviceProc<PFN_vkGetMemoryFdKHR>(device, "vkGetMemoryFdKHR"))
        return false;

    d.window = window;
    d.consumerDevice = device;
    d.consumerQueue = queue;
    d.consumerFamily = sceneGraphResource<uint32_t>(window, R::GraphicsQueueFamilyIndexResource);
    d.importSemaphore = importSemaphore;
    const auto ids = deviceIds(physical);

    const std::lock_guard lock(d.mutex);
    d.consumerIds = ids;
    ++d.epoch;
    d.attached = true;
    return true;
}

QSGTexture *VulkanMailbox::updateTexture()
{
    auto &d = *m_data;
    const auto currentTexture = [&]() { return d.displayed ? d.displayed->texture.get() : nullptr; };
    if (!d.window)
        return nullptr;

    {
        const std::lock_guard lock(d.mutex);
        if (d.failed)
            return currentTexture();
        d.consume.swap(d.pending);
    }

    auto next = d.consume.empty() ? std::shared_ptr<Slot>{} : std::move(d.consume.back());
    if (next)
        d.consume.pop_back();
    d.collectRetiredImages(next.get());
    for (const auto &slot : d.consume) {
        if (slot->retired)
            continue;

        // Drop older frames without acquiring their images. The producer's
        // wait on Returned still observes its own original ownership release.
        auto *skipped = d.consumerImage(slot);
        if (!skipped || !skipped->submit(d.consumerQueue, true, true, VK_NULL_HANDLE)) {
            d.failConsumer();
            break;
        }
        d.returnSlot(*skipped);
    }
    d.consume.clear();
    if (!next || consumerFailed())
        return currentTexture();

    auto *image = d.consumerImage(next);
    if (!image || !image->createTexture(d.window, d.consumerFamily)
        || !image->submit(d.consumerQueue, true, false, image->acquire)) {
        d.failConsumer();
        return currentTexture();
    }

    // Previous frames already submitted by Qt precede the release on this
    // queue. Until a replacement arrives the current image stays Qt-owned.
    if (auto *previous = std::exchange(d.displayed, image)) {
        if (previous->submit(d.consumerQueue, false, true, previous->release))
            d.returnSlot(*previous);
        else
            d.failConsumer();
    }
    return currentTexture();
}

bool VulkanMailbox::consumerFailed() const
{
    const std::lock_guard lock(m_data->mutex);
    return m_data->failed;
}

void VulkanMailbox::resetConsumer()
{
    auto &d = *m_data;
    {
        const std::lock_guard lock(d.mutex);
        d.attached = false;
        d.failed = false;
        d.pending.clear();
    }
    if (d.consumerQueue && !d.consumerImages.empty())
        succeeded(vkQueueWaitIdle(d.consumerQueue), "wait for Qt's graphics queue");
    d.displayed = nullptr;
    d.consumerImages.clear();
    d.consume.clear();
    d.window = nullptr;
    d.consumerDevice = VK_NULL_HANDLE;
    d.consumerQueue = VK_NULL_HANDLE;
}
