/**
 * @file
 * @brief Socle Vulkan 1.3 du moteur : bibliothèque, carte graphique, mémoire, images et présentation à l'écran.
 *
 * Aucune dépendance à un chargeur externe : les fonctions sont lues à l'exécution dans la bibliothèque Vulkan du système, ou dans
 * celle de NVIDIA Streamline quand DLSS est demandé.
 */
#pragma once
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include <QByteArray>
#include <QLibrary>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

namespace gf::vk {

/** @brief Fonctions disponibles sans instance. */
#define GF_VK_GLOBAL(X) X(CreateInstance) X(EnumerateInstanceVersion) X(EnumerateInstanceExtensionProperties) X(EnumerateInstanceLayerProperties)
/** @brief Fonctions de l'instance. */
#define GF_VK_INSTANCE(X) \
    X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceProperties2) X(GetPhysicalDeviceFeatures2) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceFormatProperties) \
    X(EnumerateDeviceExtensionProperties) X(CreateDevice)
/** @brief Fonctions d'affichage à l'écran : absentes d'un usage sans fenêtre. */
#define GF_VK_SURFACE(X) \
    X(DestroySurfaceKHR) X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(GetPhysicalDeviceSurfaceFormatsKHR) X(GetPhysicalDeviceSurfacePresentModesKHR)
/** @brief Fonctions de la carte graphique. */
#define GF_VK_DEVICE(X) \
    X(DestroyDevice) X(DeviceWaitIdle) X(GetDeviceQueue) X(QueueSubmit2) X(QueueWaitIdle) X(AllocateMemory) X(FreeMemory) X(MapMemory) \
    X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory) X(CreateImage) X(DestroyImage) \
    X(GetImageMemoryRequirements) X(BindImageMemory) X(CreateImageView) X(DestroyImageView) X(CreateSampler) X(DestroySampler) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) \
    X(DestroyPipelineLayout) X(CreateGraphicsPipelines) X(CreateComputePipelines) X(DestroyPipeline) X(CreateDescriptorPool) \
    X(DestroyDescriptorPool) X(ResetDescriptorPool) X(AllocateDescriptorSets) X(FreeDescriptorSets) X(UpdateDescriptorSets) \
    X(CreateCommandPool) X(DestroyCommandPool) X(ResetCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) \
    X(CreateFence) X(DestroyFence) X(ResetFences) X(WaitForFences) X(GetFenceStatus) X(CreateSemaphore) X(DestroySemaphore) \
    X(CmdPipelineBarrier2) X(CmdCopyBuffer) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) X(CmdBlitImage) X(CmdClearColorImage) \
    X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdSetViewport) X(CmdSetScissor) \
    X(CmdDraw) X(CmdDrawIndexed) X(CmdDispatch) X(CmdBeginRendering) X(CmdEndRendering)
/** @brief Fonctions du lancer de rayons, facultatives. */
#define GF_VK_RAYS(X) \
    X(GetBufferDeviceAddress) X(CreateAccelerationStructureKHR) X(DestroyAccelerationStructureKHR) X(GetAccelerationStructureBuildSizesKHR) \
    X(GetAccelerationStructureDeviceAddressKHR) X(CmdBuildAccelerationStructuresKHR)
/** @brief Fonctions de la chaîne d'images présentées à l'écran. */
#define GF_VK_SWAPCHAIN(X) X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(QueuePresentKHR)

/** @brief Morceau de mémoire graphique, pris dans un bloc partagé. */
struct Memory {
    int block = -1;   ///< Bloc d'origine, -1 si vide
    VkDeviceSize offset = 0, size = 0;   ///< Place dans le bloc (octets)
};
/** @brief Tampon et sa mémoire. */
struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VkDeviceSize size = 0;   ///< Taille (octets)
    void* mapped = nullptr;   ///< Adresse côté processeur, nulle si la mémoire est réservée à la carte
    Memory memory;
};
/** @brief Image, sa mémoire et sa vue complète. */
struct Image {
    VkImage handle = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;   ///< Vue sur tous les niveaux et toutes les couches
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageUsageFlags usage = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;   ///< Disposition courante de l'image entière
    int width = 0, height = 0, levels = 1, layers = 1;
    Memory memory;
};
/** @brief Description d'une image à créer. */
struct ImageDesc {
    VkFormat format = VK_FORMAT_UNDEFINED;
    int width = 1, height = 1, levels = 1, layers = 1;
    VkImageUsageFlags usage = 0;
    bool array = false;   ///< Vue en tableau, même avec une seule couche
};

/**
 * @brief Instance, carte graphique et mémoire.
 *
 * Toutes les méthodes s'appellent depuis le thread du rendu.
 */
class Context {
public:
    /** @brief Crée un contexte vide ; appeler createInstance() puis createDevice(). */
    Context() = default;
    ~Context() { destroy(); }
    Q_DISABLE_COPY(Context)

    /**
     * @brief Charge Vulkan et crée l'instance.
     *
     * @param libraries bibliothèques à essayer dans l'ordre ; vide pour celle du système
     * @param extensions extensions d'instance exigées, en général celles de la fenêtre
     * @param validation vrai pour activer la couche de contrôle de Khronos si elle est installée
     * @param[out] error raison de l'échec
     * @return faux si Vulkan 1.3 est absent
     */
    bool createInstance(const QStringList& libraries, const QList<QByteArray>& extensions, bool validation, QString& error);
    /**
     * @brief Choisit une carte graphique et l'ouvre.
     *
     * @param surface surface à alimenter, ou VK_NULL_HANDLE pour un rendu sans fenêtre
     * @param[out] error raison de l'échec
     * @return faux si aucune carte ne convient
     */
    bool createDevice(VkSurfaceKHR surface, QString& error);
    /** @brief Libère tout ; les ressources encore utilisées par la carte sont attendues. */
    void destroy();
    /**
     * @brief Carte graphique et version de Vulkan.
     * @return un texte à afficher
     */
    QString describe() const;
    /**
     * @brief Bibliothèque Vulkan chargée.
     * @return son nom
     */
    QString libraryName() const { return m_library.fileName(); }

    /**
     * @brief Crée un tampon.
     *
     * @param size taille (octets)
     * @param usage usages Vulkan
     * @param host vrai pour une mémoire visible du processeur
     * @param readback vrai si le processeur va relire le tampon
     * @return le tampon ; son champ @c handle est nul en cas d'échec
     */
    Buffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host, bool readback = false);
    /**
     * @brief Crée une image et sa vue.
     *
     * @param desc description
     * @return l'image ; son champ @c handle est nul en cas d'échec
     */
    Image createImage(const ImageDesc& desc);
    /**
     * @brief Crée une vue partielle d'une image.
     *
     * @param image image
     * @param layer couche, ou -1 pour toutes
     * @param level niveau
     * @return la vue, à détruire par l'appelant
     */
    VkImageView createView(const Image& image, int layer, int level);
    /**
     * @brief Détruit un tampon quand la carte ne s'en sert plus.
     * @param b tampon, remis à zéro
     */
    void release(Buffer& b);
    /**
     * @brief Détruit une image quand la carte ne s'en sert plus.
     * @param i image, remise à zéro
     */
    void release(Image& i);
    /**
     * @brief Remet une action jusqu'à ce que la carte ait fini l'image en cours.
     * @param action action à exécuter
     */
    void later(std::function<void()> action);
    /**
     * @brief Exécute les actions remises qui ne risquent plus rien.
     * @param finished numéro de la dernière image terminée par la carte
     */
    void collect(quint64 finished);
    quint64 frame = 0;   ///< Numéro de l'image en préparation, tenu par le moteur

    /**
     * @brief Dit si une fonction demandée par le moteur est offerte pour un format.
     *
     * @param format format
     * @param wanted fonctions voulues, pour une disposition optimale
     * @return vrai si toutes sont offertes
     */
    bool supports(VkFormat format, VkFormatFeatureFlags wanted) const;
    /**
     * @brief Mémoire propre à la carte graphique.
     * @return la taille du plus grand tas local (octets), 0 si elle est inconnue
     */
    VkDeviceSize localMemory() const {
        VkDeviceSize most = 0;
        for (quint32 i = 0; i < m_types.memoryHeapCount; ++i)
            if (m_types.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) most = qMax(most, m_types.memoryHeaps[i].size);
        return most;
    }

    PFN_vkGetInstanceProcAddr GetInstanceProcAddr = nullptr;   ///< Lecture des fonctions de l'instance
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr = nullptr;   ///< Lecture des fonctions de la carte
#define X(name) PFN_vk##name name = nullptr;
    GF_VK_GLOBAL(X) GF_VK_INSTANCE(X) GF_VK_SURFACE(X) GF_VK_DEVICE(X) GF_VK_SWAPCHAIN(X) GF_VK_RAYS(X)
#undef X

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;   ///< File unique : dessin, calcul, copies et présentation
    quint32 family = 0;   ///< Famille de cette file
    VkPhysicalDeviceProperties properties = {};
    bool canWireframe = false;   ///< Mode fil de fer possible
    float anisotropy = 1.f;   ///< Filtrage anisotrope maximal, 1 s'il est absent
    bool rays = false;   ///< Lancer de rayons possible : VK_KHR_ray_query et VK_KHR_acceleration_structure
    quint32 scratchAlign = 256;   ///< Alignement du tampon de travail d'une structure d'accélération (octets)
    /** @brief Adresse d'un tampon créé avec VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT. */
    VkDeviceAddress address(const Buffer& b) const;
    int validationErrors = 0;   ///< Erreurs signalées par la couche de contrôle

private:
    /** @brief Bloc de mémoire, découpé à la demande. */
    struct Block {
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        quint32 type = 0;   ///< Type de mémoire Vulkan
        bool images = false;   ///< Images et tampons ne partagent pas un bloc : Vulkan imposerait des écarts entre eux
        char* mapped = nullptr;
        struct Range { VkDeviceSize offset, size; };
        QList<Range> free;   ///< Places libres, par adresse croissante
    };
    /** @brief Action remise à plus tard. */
    struct Pending { quint64 frame; std::function<void()> run; };
    /**
     * @brief Réserve de la mémoire.
     *
     * @param need besoins annoncés par Vulkan
     * @param wanted propriétés exigées
     * @param preferred propriétés souhaitées en plus
     * @param images vrai pour une image
     * @param[out] out morceau obtenu
     * @return faux si la mémoire manque
     */
    bool allocate(const VkMemoryRequirements& need, VkMemoryPropertyFlags wanted, VkMemoryPropertyFlags preferred, bool images, Memory& out);
    /**
     * @brief Rend un morceau à son bloc.
     * @param m morceau
     */
    void giveBack(const Memory& m);

    QLibrary m_library;
    QList<Block> m_blocks;
    QList<Pending> m_pending;
    VkPhysicalDeviceMemoryProperties m_types = {};
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
};

/** @brief Images présentées à l'écran. */
class Swapchain {
public:
    /**
     * @brief Prépare une chaîne pour une surface.
     *
     * @param context contexte, qui doit survivre à la chaîne
     * @param surface surface ; elle reste à l'appelant
     */
    Swapchain(Context& context, VkSurfaceKHR surface) : vk(context), m_surface(surface) {}
    ~Swapchain();
    Q_DISABLE_COPY(Swapchain)
    /**
     * @brief Prend l'image suivante, en recréant la chaîne si la fenêtre a changé.
     *
     * @param width largeur de la fenêtre (pixels)
     * @param height hauteur de la fenêtre (pixels)
     * @param acquired sémaphore signalé quand l'image est libre
     * @return faux si rien ne peut être affiché pour l'instant, par exemple une fenêtre réduite
     */
    bool acquire(int width, int height, VkSemaphore acquired);
    /** @brief Montre l'image, une fois rendered() signalé. */
    void present();
    /** @brief Image prise. */
    VkImage image() const { return m_images[int(m_index)]; }
    /** @brief Sémaphore à signaler à la fin du dessin. */
    VkSemaphore rendered() const { return m_rendered[int(m_index)]; }
    int width = 0, height = 0;   ///< Taille des images (pixels)

private:
    /**
     * @brief Crée ou recrée la chaîne.
     * @param w largeur souhaitée
     * @param h hauteur souhaitée
     * @return faux si la fenêtre n'a pas de surface visible
     */
    bool build(int w, int h);
    /** @brief Détruit la chaîne. */
    void clear();
    Context& vk;
    VkSurfaceKHR m_surface;
    VkSwapchainKHR m_chain = VK_NULL_HANDLE;
    QList<VkImage> m_images;
    QList<VkSemaphore> m_rendered;   ///< Un par image : la présentation peut encore s'en servir
    quint32 m_index = 0;
    int m_askedW = 0, m_askedH = 0;   ///< Taille demandée à la dernière création
    bool m_stale = true;   ///< Vrai s'il faut recréer la chaîne
};

} // namespace gf::vk
