/**
 * @file
 * @brief Implémentation du socle Vulkan.
 */
#include "Vk.h"
#include <QCoreApplication>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

namespace gf::vk {
namespace {
constexpr VkDeviceSize kBlock = VkDeviceSize(64) << 20;   ///< Taille d'un bloc de mémoire (octets)

/** @brief Reçoit les messages de la couche de contrôle, les écrit et compte les erreurs. */
VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT,
                                         const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    std::fprintf(stderr, "[Vulkan] %s\n", data->pMessage);
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) ++static_cast<Context*>(user)->validationErrors;
    return VK_FALSE;
}

/** @brief Arrondit au multiple supérieur. */
VkDeviceSize alignUp(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; }
}

/**
 * @brief Charge Vulkan et crée l'instance.
 *
 * @details Essaie chaque bibliothèque jusqu'à la première utilisable. Celle de Streamline offre les mêmes fonctions que celle du
 * système et ajoute seule les extensions dont DLSS a besoin.
 */
bool Context::createInstance(const QStringList& libraries, const QList<QByteArray>& extensions, bool validation, QString& error) {
#ifdef _WIN32
    QStringList names = libraries;
    names << QStringLiteral("vulkan-1");
#else
    QStringList names = libraries;
    names << QStringLiteral("libvulkan.so.1") << QStringLiteral("vulkan");
#endif
    for (const QString& name : std::as_const(names)) {
        m_library.setFileName(name);
        if (!m_library.load()) continue;
        GetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(m_library.resolve("vkGetInstanceProcAddr"));
        GetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(m_library.resolve("vkGetDeviceProcAddr"));
        if (GetInstanceProcAddr) break;
    }
    if (!GetInstanceProcAddr) { error = QCoreApplication::translate("Engine", "Bibliothèque Vulkan introuvable : installer ou mettre à jour le pilote de la carte graphique."); return false; }
#define X(name) name = reinterpret_cast<PFN_vk##name>(GetInstanceProcAddr(nullptr, "vk" #name));
    GF_VK_GLOBAL(X)
#undef X
    quint32 version = 0;
    if (!CreateInstance || !EnumerateInstanceVersion || EnumerateInstanceVersion(&version) != VK_SUCCESS || version < VK_API_VERSION_1_3) {
        error = QCoreApplication::translate("Engine", "Vulkan 1.3 requis, version installée : %1.%2").arg(VK_API_VERSION_MAJOR(version)).arg(VK_API_VERSION_MINOR(version));
        return false;
    }

    QList<const char*> wanted, layers;
    for (const QByteArray& e : extensions) wanted.append(e.constData());
    static const char* kValidation = "VK_LAYER_KHRONOS_validation";
    if (validation) {
        quint32 n = 0;
        EnumerateInstanceLayerProperties(&n, nullptr);
        QList<VkLayerProperties> found(n);
        EnumerateInstanceLayerProperties(&n, found.data());
        for (const VkLayerProperties& l : std::as_const(found))
            if (std::strcmp(l.layerName, kValidation) == 0) { layers.append(kValidation); wanted.append(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); }
    }
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Estreol Globe 3D";
    app.pEngineName = "Estreol Globe 3D";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = quint32(wanted.size());
    info.ppEnabledExtensionNames = wanted.constData();
    info.enabledLayerCount = quint32(layers.size());
    info.ppEnabledLayerNames = layers.constData();
    if (const VkResult r = CreateInstance(&info, nullptr, &instance); r != VK_SUCCESS) {
        error = QCoreApplication::translate("Engine", "Création de l'instance Vulkan impossible (code %1)").arg(int(r));
        return false;
    }
#define X(name) \
    name = reinterpret_cast<PFN_vk##name>(GetInstanceProcAddr(instance, "vk" #name)); \
    if (!name) { error = QCoreApplication::translate("Engine", "Fonction Vulkan absente : %1").arg(QStringLiteral("vk" #name)); return false; }
    GF_VK_INSTANCE(X)
#undef X
#define X(name) name = reinterpret_cast<PFN_vk##name>(GetInstanceProcAddr(instance, "vk" #name));
    GF_VK_SURFACE(X)
#undef X
    if (!GetDeviceProcAddr) GetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetInstanceProcAddr(instance, "vkGetDeviceProcAddr"));
    if (!layers.isEmpty())
        if (const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(GetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"))) {
            VkDebugUtilsMessengerCreateInfoEXT m = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
            m.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
            m.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
            m.pfnUserCallback = onMessage;
            m.pUserData = this;
            create(instance, &m, nullptr, &m_messenger);
        }
    return true;
}

/**
 * @brief Choisit une carte graphique et l'ouvre.
 *
 * @details Écarte les cartes sans Vulkan 1.3, sans les fonctions utilisées par le moteur, ou sans file capable à la fois de dessiner,
 * de calculer et d'afficher. Préfère ensuite une carte dédiée, puis intégrée, puis un pilote logiciel.
 */
bool Context::createDevice(VkSurfaceKHR surface, QString& error) {
    quint32 n = 0;
    EnumeratePhysicalDevices(instance, &n, nullptr);
    QList<VkPhysicalDevice> cards(n);
    EnumeratePhysicalDevices(instance, &n, cards.data());
    int best = -1;
    QString reasons;
    for (VkPhysicalDevice card : std::as_const(cards)) {
        VkPhysicalDeviceProperties p = {};
        GetPhysicalDeviceProperties(card, &p);
        const auto refuse = [&](const QString& why) { reasons += QStringLiteral("\n- %1 : %2").arg(QString::fromUtf8(p.deviceName), why); };
        if (p.apiVersion < VK_API_VERSION_1_3) { refuse(QCoreApplication::translate("Engine", "Vulkan 1.3 absent, mettre à jour le pilote")); continue; }
        VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 f = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f13};
        GetPhysicalDeviceFeatures2(card, &f);
        if (!f13.dynamicRendering || !f13.synchronization2 || !f.features.shaderSampledImageArrayDynamicIndexing) { refuse(QCoreApplication::translate("Engine", "fonctions requises absentes")); continue; }
        quint32 k = 0;
        GetPhysicalDeviceQueueFamilyProperties(card, &k, nullptr);
        QList<VkQueueFamilyProperties> families(k);
        GetPhysicalDeviceQueueFamilyProperties(card, &k, families.data());
        int chosen = -1;
        for (quint32 i = 0; i < k && chosen < 0; ++i) {
            constexpr VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if ((families[int(i)].queueFlags & need) != need) continue;
            VkBool32 shows = VK_TRUE;
            if (surface && (!GetPhysicalDeviceSurfaceSupportKHR || GetPhysicalDeviceSurfaceSupportKHR(card, i, surface, &shows) != VK_SUCCESS)) shows = VK_FALSE;
            if (shows) chosen = int(i);
        }
        if (chosen < 0) { refuse(QCoreApplication::translate("Engine", "ne peut pas afficher dans cette fenêtre")); continue; }
        const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
        if (score <= best) continue;
        best = score;
        gpu = card;
        family = quint32(chosen);
        properties = p;
        canWireframe = f.features.fillModeNonSolid;
        anisotropy = f.features.samplerAnisotropy ? qMin(8.f, p.limits.maxSamplerAnisotropy) : 1.f;
    }
    if (best < 0) { error = QCoreApplication::translate("Engine", "Aucune carte graphique utilisable.") + reasons; return false; }

    // Lancer de rayons : facultatif. GF_RAYONS=0 dans l'environnement l'écarte, pour comparer ou contourner un pilote défaillant.
    rays = false;
    if (qgetenv("GF_RAYONS") != QByteArray("0")) {
        quint32 k = 0;
        EnumerateDeviceExtensionProperties(gpu, nullptr, &k, nullptr);
        QList<VkExtensionProperties> offered(k);
        EnumerateDeviceExtensionProperties(gpu, nullptr, &k, offered.data());
        const auto has = [&](const char* name) { for (const VkExtensionProperties& e : std::as_const(offered)) if (std::strcmp(e.extensionName, name) == 0) return true; return false; };
        if (has(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) && has(VK_KHR_RAY_QUERY_EXTENSION_NAME) && has(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME)) {
            VkPhysicalDeviceRayQueryFeaturesKHR query = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
            VkPhysicalDeviceAccelerationStructureFeaturesKHR structure = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &query};
            VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &structure};
            VkPhysicalDeviceFeatures2 f = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12};
            GetPhysicalDeviceFeatures2(gpu, &f);
            rays = query.rayQuery && structure.accelerationStructure && f12.bufferDeviceAddress;
            VkPhysicalDeviceAccelerationStructurePropertiesKHR limits = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
            VkPhysicalDeviceProperties2 p = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &limits};
            GetPhysicalDeviceProperties2(gpu, &p);
            scratchAlign = qMax(quint32(1), limits.minAccelerationStructureScratchOffsetAlignment);
        }
    }
    const float priority = 1.f;
    VkDeviceQueueCreateInfo q = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex = family;
    q.queueCount = 1;
    q.pQueuePriorities = &priority;
    VkPhysicalDeviceRayQueryFeaturesKHR query = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    query.rayQuery = VK_TRUE;
    VkPhysicalDeviceAccelerationStructureFeaturesKHR structure = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &query};
    structure.accelerationStructure = VK_TRUE;
    VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &structure};
    f12.bufferDeviceAddress = VK_TRUE;
    VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    if (rays) f13.pNext = &f12;
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceFeatures2 f = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f13};
    f.features.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
    f.features.samplerAnisotropy = anisotropy > 1.f;
    f.features.fillModeNonSolid = canWireframe;
    QList<const char*> extensions;
    if (surface) extensions.append(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    if (rays) for (const char* e : {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME}) extensions.append(e);
    VkDeviceCreateInfo info = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f};
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &q;
    info.enabledExtensionCount = quint32(extensions.size());
    info.ppEnabledExtensionNames = extensions.constData();
    if (const VkResult r = CreateDevice(gpu, &info, nullptr, &device); r != VK_SUCCESS) {
        error = QCoreApplication::translate("Engine", "Ouverture de la carte « %1 » impossible (code %2)").arg(QString::fromUtf8(properties.deviceName)).arg(int(r));
        return false;
    }
#define X(name) \
    name = reinterpret_cast<PFN_vk##name>(GetDeviceProcAddr(device, "vk" #name)); \
    if (!name) { error = QCoreApplication::translate("Engine", "Fonction Vulkan absente : %1").arg(QStringLiteral("vk" #name)); return false; }
    GF_VK_DEVICE(X)
    if (surface) { GF_VK_SWAPCHAIN(X) }
#undef X
#define X(name) \
    name = reinterpret_cast<PFN_vk##name>(GetDeviceProcAddr(device, "vk" #name)); \
    if (!name) rays = false;
    if (rays) { GF_VK_RAYS(X) }
#undef X
    GetDeviceQueue(device, family, 0, &queue);
    GetPhysicalDeviceMemoryProperties(gpu, &m_types);
    return true;
}

/**
 * @brief Libère tout.
 *
 * @details Attend la fin du travail de la carte, exécute les destructions en attente, puis libère les blocs de mémoire.
 */
void Context::destroy() {
    if (device) {
        if (DeviceWaitIdle) DeviceWaitIdle(device);
        collect(~quint64(0));
        for (const Block& b : std::as_const(m_blocks))
            if (b.memory) FreeMemory(device, b.memory, nullptr);
        m_blocks.clear();
        if (DestroyDevice) DestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
    }
    if (instance) {
        if (m_messenger)
            if (const auto drop = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(GetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"))) drop(instance, m_messenger, nullptr);
        m_messenger = VK_NULL_HANDLE;
        if (DestroyInstance) DestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
}

QString Context::describe() const {
    if (!device) return {};
    return QStringLiteral("%1 - Vulkan %2.%3").arg(QString::fromUtf8(properties.deviceName))
        .arg(VK_API_VERSION_MAJOR(properties.apiVersion)).arg(VK_API_VERSION_MINOR(properties.apiVersion));
}

bool Context::supports(VkFormat format, VkFormatFeatureFlags wanted) const {
    VkFormatProperties p = {};
    GetPhysicalDeviceFormatProperties(gpu, format, &p);
    return (p.optimalTilingFeatures & wanted) == wanted;
}

/**
 * @brief Réserve de la mémoire.
 *
 * @details Vulkan limite le nombre de réservations (4096 sur beaucoup de cartes) : les tuiles se partagent donc de grands blocs. Prend la
 * première place assez grande d'un bloc du bon type, sinon ouvre un bloc. Une grosse ressource a son propre bloc.
 */
bool Context::allocate(const VkMemoryRequirements& need, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags preferred, bool images, Memory& out) {
    int type = -1;
    for (const VkMemoryPropertyFlags flags : {wanted | preferred, wanted}) {
        for (quint32 i = 0; i < m_types.memoryTypeCount && type < 0; ++i)
            if ((need.memoryTypeBits >> i & 1) && (m_types.memoryTypes[i].propertyFlags & flags) == flags) type = int(i);
        if (type >= 0) break;
    }
    if (type < 0) return false;
    for (int b = 0; b < int(m_blocks.size()); ++b) {
        Block& block = m_blocks[b];
        if (!block.memory || block.type != quint32(type) || block.images != images) continue;
        for (qsizetype i = 0; i < block.free.size(); ++i) {
            const Block::Range r = block.free.at(i);
            const VkDeviceSize start = alignUp(r.offset, need.alignment), end = start + need.size;
            if (end > r.offset + r.size) continue;
            block.free.removeAt(i);
            if (end < r.offset + r.size) block.free.insert(i, Block::Range{end, r.offset + r.size - end});
            if (start > r.offset) block.free.insert(i, Block::Range{r.offset, start - r.offset});
            out = {b, start, need.size};
            return true;
        }
    }
    Block block;
    block.size = qMax(need.size, kBlock);
    block.type = quint32(type);
    block.images = images;
    VkMemoryAllocateInfo info = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    info.allocationSize = block.size;
    info.memoryTypeIndex = block.type;
    VkMemoryAllocateFlagsInfo reachable = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};   // les shaders lisent certains tampons par leur adresse
    reachable.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    if (rays && !images) info.pNext = &reachable;
    if (AllocateMemory(device, &info, nullptr, &block.memory) != VK_SUCCESS) {
        block.size = info.allocationSize = need.size;   // mémoire presque pleine : juste ce qu'il faut
        if (AllocateMemory(device, &info, nullptr, &block.memory) != VK_SUCCESS) return false;
    }
    if (m_types.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        void* p = nullptr;
        MapMemory(device, block.memory, 0, VK_WHOLE_SIZE, 0, &p);
        block.mapped = static_cast<char*>(p);
    }
    if (block.size > need.size) block.free.append(Block::Range{need.size, block.size - need.size});
    int slot = -1;
    for (int b = 0; b < int(m_blocks.size()); ++b)
        if (!m_blocks[b].memory) slot = b;
    if (slot < 0) { slot = int(m_blocks.size()); m_blocks.append(Block()); }
    m_blocks[slot] = block;
    out = {slot, 0, need.size};
    return true;
}

/**
 * @brief Rend un morceau à son bloc.
 *
 * @details Remet la place dans la liste, triée par adresse, et la soude à ses voisines. Un bloc devenu vide est rendu au système.
 */
void Context::giveBack(const Memory& m) {
    if (m.block < 0) return;
    Block& b = m_blocks[m.block];
    qsizetype at = 0;
    while (at < b.free.size() && b.free.at(at).offset < m.offset) ++at;
    b.free.insert(at, Block::Range{m.offset, m.size});
    for (qsizetype i = qMax(qsizetype(0), at - 1); i + 1 < b.free.size() && i <= at;) {
        if (b.free.at(i).offset + b.free.at(i).size == b.free.at(i + 1).offset) { b.free[i].size += b.free.at(i + 1).size; b.free.removeAt(i + 1); }
        else ++i;
    }
    if (b.free.size() == 1 && b.free.first().size == b.size) {
        FreeMemory(device, b.memory, nullptr);
        b = Block();
    }
}

Buffer Context::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host, bool readback) {
    Buffer b;
    VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = qMax(size, VkDeviceSize(16));
    info.usage = usage;
    if (CreateBuffer(device, &info, nullptr, &b.handle) != VK_SUCCESS) return {};
    VkMemoryRequirements need = {};
    GetBufferMemoryRequirements(device, b.handle, &need);
    const VkMemoryPropertyFlags wanted = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if (!allocate(need, wanted, readback ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0, false, b.memory)) { DestroyBuffer(device, b.handle, nullptr); return {}; }
    const Block& block = m_blocks.at(b.memory.block);
    BindBufferMemory(device, b.handle, block.memory, b.memory.offset);
    b.size = info.size;
    b.mapped = host ? block.mapped + b.memory.offset : nullptr;
    return b;
}

VkDeviceAddress Context::address(const Buffer& b) const {
    VkBufferDeviceAddressInfo info = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    info.buffer = b.handle;
    return GetBufferDeviceAddress(device, &info);
}

Image Context::createImage(const ImageDesc& d) {
    Image i;
    VkImageCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = d.format;
    info.extent = {quint32(d.width), quint32(d.height), 1};
    info.mipLevels = quint32(d.levels);
    info.arrayLayers = quint32(d.layers);
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = d.usage;
    if (CreateImage(device, &info, nullptr, &i.handle) != VK_SUCCESS) return {};
    VkMemoryRequirements need = {};
    GetImageMemoryRequirements(device, i.handle, &need);
    if (!allocate(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, true, i.memory)) { DestroyImage(device, i.handle, nullptr); return {}; }
    BindImageMemory(device, i.handle, m_blocks.at(i.memory.block).memory, i.memory.offset);
    i.format = d.format;
    i.aspect = d.format == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    i.usage = d.usage;
    i.width = d.width; i.height = d.height; i.levels = d.levels; i.layers = d.layers;
    VkImageViewCreateInfo v = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = i.handle;
    v.viewType = d.array || d.layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    v.format = d.format;
    v.subresourceRange = {i.aspect, 0, info.mipLevels, 0, info.arrayLayers};
    if (CreateImageView(device, &v, nullptr, &i.view) != VK_SUCCESS) { DestroyImage(device, i.handle, nullptr); giveBack(i.memory); return {}; }
    return i;
}

VkImageView Context::createView(const Image& image, int layer, int level) {
    VkImageViewCreateInfo v = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = image.handle;
    v.viewType = layer < 0 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    v.format = image.format;
    v.subresourceRange = {image.aspect, quint32(level), 1, quint32(qMax(0, layer)), layer < 0 ? quint32(image.layers) : 1u};
    VkImageView view = VK_NULL_HANDLE;
    CreateImageView(device, &v, nullptr, &view);
    return view;
}

void Context::release(Buffer& b) {
    if (!b.handle) return;
    later([this, handle = b.handle, memory = b.memory] { DestroyBuffer(device, handle, nullptr); giveBack(memory); });
    b = Buffer();
}

void Context::release(Image& i) {
    if (!i.handle) return;
    later([this, handle = i.handle, view = i.view, memory = i.memory] {
        DestroyImageView(device, view, nullptr);
        DestroyImage(device, handle, nullptr);
        giveBack(memory);
    });
    i = Image();
}

void Context::later(std::function<void()> action) { m_pending.append(Pending{frame, std::move(action)}); }

void Context::collect(quint64 finished) {
    qsizetype done = 0;
    while (done < m_pending.size() && m_pending.at(done).frame <= finished) m_pending[done++].run();   // les numéros sont croissants
    if (done) m_pending.erase(m_pending.begin(), m_pending.begin() + done);
}

// --- Présentation ---------------------------------------------------------------------

Swapchain::~Swapchain() { clear(); }

void Swapchain::clear() {
    if (!m_chain) return;
    vk.DeviceWaitIdle(vk.device);
    for (VkSemaphore s : std::as_const(m_rendered)) vk.DestroySemaphore(vk.device, s, nullptr);
    vk.DestroySwapchainKHR(vk.device, m_chain, nullptr);
    m_rendered.clear();
    m_images.clear();
    m_chain = VK_NULL_HANDLE;
}

/**
 * @brief Crée ou recrée la chaîne.
 *
 * @details Demande des images sans correction gamma, car composite.frag l'a déjà faite. Le mode FIFO suit la fréquence de l'écran et
 * existe toujours.
 */
bool Swapchain::build(int w, int h) {
    clear();
    VkSurfaceCapabilitiesKHR caps = {};
    if (vk.GetPhysicalDeviceSurfaceCapabilitiesKHR(vk.gpu, m_surface, &caps) != VK_SUCCESS) return false;
    VkExtent2D size = caps.currentExtent;
    if (size.width == ~0u) size = {qBound(caps.minImageExtent.width, quint32(w), caps.maxImageExtent.width), qBound(caps.minImageExtent.height, quint32(h), caps.maxImageExtent.height)};
    if (size.width == 0 || size.height == 0 || !(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return false;
    quint32 n = 0;
    vk.GetPhysicalDeviceSurfaceFormatsKHR(vk.gpu, m_surface, &n, nullptr);
    QList<VkSurfaceFormatKHR> formats(n);
    vk.GetPhysicalDeviceSurfaceFormatsKHR(vk.gpu, m_surface, &n, formats.data());
    if (formats.isEmpty()) return false;
    VkSurfaceFormatKHR format = formats.first();
    for (const VkSurfaceFormatKHR& f : std::as_const(formats))
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { format = f; break; }
    VkSwapchainCreateInfoKHR info = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    info.surface = m_surface;
    info.minImageCount = caps.maxImageCount ? qMin(caps.minImageCount + 1, caps.maxImageCount) : caps.minImageCount + 1;
    info.imageFormat = format.format;
    info.imageColorSpace = format.colorSpace;
    info.imageExtent = size;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | (caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    if (vk.CreateSwapchainKHR(vk.device, &info, nullptr, &m_chain) != VK_SUCCESS) { m_chain = VK_NULL_HANDLE; return false; }
    vk.GetSwapchainImagesKHR(vk.device, m_chain, &n, nullptr);
    m_images = QList<VkImage>(n);
    vk.GetSwapchainImagesKHR(vk.device, m_chain, &n, m_images.data());
    for (quint32 i = 0; i < n; ++i) {
        const VkSemaphoreCreateInfo s = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore semaphore = VK_NULL_HANDLE;
        vk.CreateSemaphore(vk.device, &s, nullptr, &semaphore);
        m_rendered.append(semaphore);
    }
    width = int(size.width);
    height = int(size.height);
    m_askedW = w;
    m_askedH = h;
    m_stale = false;
    return true;
}

bool Swapchain::acquire(int w, int h, VkSemaphore acquired) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if ((m_stale || !m_chain || w != m_askedW || h != m_askedH) && !build(w, h)) return false;
        const VkResult r = vk.AcquireNextImageKHR(vk.device, m_chain, 1000000000ull, acquired, VK_NULL_HANDLE, &m_index);
        if (r == VK_SUCCESS) return true;
        m_stale = true;
        if (r == VK_SUBOPTIMAL_KHR) return true;   // image utilisable ; la chaîne sera refaite à l'image suivante
        if (r != VK_ERROR_OUT_OF_DATE_KHR) return false;
    }
    return false;
}

void Swapchain::present() {
    const VkSemaphore wait = rendered();
    VkPresentInfoKHR info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &wait;
    info.swapchainCount = 1;
    info.pSwapchains = &m_chain;
    info.pImageIndices = &m_index;
    if (vk.QueuePresentKHR(vk.queue, &info) != VK_SUCCESS) m_stale = true;
}

} // namespace gf::vk
