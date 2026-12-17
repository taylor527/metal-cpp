#define NS_PRIVATE_IMPLEMENTATION
#define MTL_PRIVATE_IMPLEMENTATION
#define MTK_PRIVATE_IMPLEMENTATION
#define CA_PRIVATE_IMPLEMENTATION

#include <Metal/Metal.hpp>
#include <AppKit/AppKit.hpp>
#include <MetalKit/MetalKit.hpp>

#include <chrono>
#include <fstream>
#include <sstream>
#include <iostream>
#include <filesystem>
#include <simd/simd.h>
#include <mach-o/dyld.h>

// 粒子数量
constexpr int NUM_PARTICLES = 10000;

// 对应 Shader 中的结构体
struct Uniforms {
    float time;
    float _padding;
    simd::float2 resolution;
};

struct Particle {
    simd::float2 position;
    simd::float4 color;
};

// 获取可执行文件所在目录
std::filesystem::path getExecutableDir() {
    char path[1024];
    uint32_t size = sizeof(path);
    if (_NSGetExecutablePath(path, &size) == 0) {
        return std::filesystem::path(path).parent_path();
    }
    return std::filesystem::current_path();
}

// 读取文件内容
std::string readFile(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        std::cerr << "Error: Failed to open shader file at: " << filepath << std::endl;
        std::cerr << "Current working directory: " << std::filesystem::current_path() << std::endl;
        return "";
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

class Renderer : public MTK::ViewDelegate {
public:
    MTL::Device* _pDevice;
    MTL::CommandQueue* _pCommandQueue;
    MTL::RenderPipelineState* _pRenderPSO;
    MTL::ComputePipelineState* _pComputePSO;
    MTL::Buffer* _pParticleBuffer;
    std::chrono::time_point<std::chrono::high_resolution_clock> _startTime;

    Renderer(MTL::Device* pDevice) : _pDevice(pDevice) {
        _pCommandQueue = _pDevice->newCommandQueue();
        buildShaders();
        buildBuffers();
        _startTime = std::chrono::high_resolution_clock::now();
    }

    ~Renderer() {
        _pParticleBuffer->release();
        _pComputePSO->release();
        _pRenderPSO->release();
        _pCommandQueue->release();
        _pDevice->release();
    }

    void buildBuffers() {
        // 创建粒子缓冲区
        _pParticleBuffer = _pDevice->newBuffer(
            sizeof(Particle) * NUM_PARTICLES,
            MTL::ResourceStorageModeShared
        );
    }

    void buildShaders() {
        using NS::StringEncoding::UTF8StringEncoding;

        // 读取 Shader 源码
        std::filesystem::path shaderPath = getExecutableDir() / "Shaders.metal";
        std::string shaderSource = readFile(shaderPath.string());
        if (shaderSource.empty()) return;

        NS::String* pSource = NS::String::string(shaderSource.c_str(), UTF8StringEncoding);

        // 运行时编译 Shader
        MTL::CompileOptions* pOptions = MTL::CompileOptions::alloc()->init();
        NS::Error* pError = nullptr;
        MTL::Library* pLibrary = _pDevice->newLibrary(pSource, pOptions, &pError);
        pOptions->release();

        if (!pLibrary) {
            std::cerr << "Shader Compile Error: " << pError->localizedDescription()->utf8String() << std::endl;
            return;
        }

        // 创建 Compute Pipeline
        MTL::Function* pComputeFn = pLibrary->newFunction(NS::String::string("computeParticles", UTF8StringEncoding));
        if (pComputeFn) {
            _pComputePSO = _pDevice->newComputePipelineState(pComputeFn, &pError);
            if (!_pComputePSO) {
                std::cerr << "Compute PSO Error: " << pError->localizedDescription()->utf8String() << std::endl;
            }
            pComputeFn->release();
        }

        // 创建 Render Pipeline
        MTL::Function* pVertexFn = pLibrary->newFunction(NS::String::string("vertexMain", UTF8StringEncoding));
        MTL::Function* pFragFn = pLibrary->newFunction(NS::String::string("fragmentMain", UTF8StringEncoding));

        MTL::RenderPipelineDescriptor* pDesc = MTL::RenderPipelineDescriptor::alloc()->init();
        pDesc->setVertexFunction(pVertexFn);
        pDesc->setFragmentFunction(pFragFn);
        pDesc->colorAttachments()->object(0)->setPixelFormat(MTL::PixelFormatBGRA8Unorm);
        
        // 开启混合 (Alpha Blending)
        pDesc->colorAttachments()->object(0)->setBlendingEnabled(true);
        pDesc->colorAttachments()->object(0)->setSourceRGBBlendFactor(MTL::BlendFactorSourceAlpha);
        pDesc->colorAttachments()->object(0)->setDestinationRGBBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);
        pDesc->colorAttachments()->object(0)->setSourceAlphaBlendFactor(MTL::BlendFactorSourceAlpha);
        pDesc->colorAttachments()->object(0)->setDestinationAlphaBlendFactor(MTL::BlendFactorOneMinusSourceAlpha);

        _pRenderPSO = _pDevice->newRenderPipelineState(pDesc, &pError);
        if (!_pRenderPSO) {
            std::cerr << "Render PSO Error: " << pError->localizedDescription()->utf8String() << std::endl;
        }

        pVertexFn->release();
        pFragFn->release();
        pDesc->release();
        pLibrary->release();
    }

    virtual void drawInMTKView(MTK::View* pView) override {
        NS::AutoreleasePool* pPool = NS::AutoreleasePool::alloc()->init();

        auto now = std::chrono::high_resolution_clock::now();
        std::chrono::duration<float> elapsed = now - _startTime;
        
        Uniforms uniforms;
        uniforms.time = elapsed.count();
        uniforms.resolution = simd::float2{
            static_cast<float>(pView->drawableSize().width),
            static_cast<float>(pView->drawableSize().height)
        };

        MTL::CommandBuffer* pCmd = _pCommandQueue->commandBuffer();

        // Compute pass: 计算粒子位置
        MTL::ComputeCommandEncoder* pComputeEnc = pCmd->computeCommandEncoder();
        pComputeEnc->setComputePipelineState(_pComputePSO);
        pComputeEnc->setBuffer(_pParticleBuffer, 0, 0);
        pComputeEnc->setBytes(&uniforms, sizeof(Uniforms), 1);
        
        MTL::Size gridSize = MTL::Size(NUM_PARTICLES, 1, 1);
        NS::UInteger threadGroupSize = _pComputePSO->maxTotalThreadsPerThreadgroup();
        if (threadGroupSize > NUM_PARTICLES) {
            threadGroupSize = NUM_PARTICLES;
        }
        MTL::Size threadgroupSize = MTL::Size(threadGroupSize, 1, 1);
        pComputeEnc->dispatchThreads(gridSize, threadgroupSize);
        pComputeEnc->endEncoding();

        // Render pass: 渲染粒子
        MTL::RenderPassDescriptor* pRpd = pView->currentRenderPassDescriptor();
        if (pRpd) {
            MTL::RenderCommandEncoder* pRenderEnc = pCmd->renderCommandEncoder(pRpd);
            pRenderEnc->setRenderPipelineState(_pRenderPSO);
            pRenderEnc->setVertexBuffer(_pParticleBuffer, 0, 0);
            pRenderEnc->drawPrimitives(MTL::PrimitiveTypePoint, NS::UInteger(0), NS::UInteger(NUM_PARTICLES));
            pRenderEnc->endEncoding();
            pCmd->presentDrawable(pView->currentDrawable());
        }

        pCmd->commit();
        pPool->release();
    }

    virtual void drawableSizeWillChange(MTK::View* pView, CGSize size) override {
        // 窗口大小改变时自动更新，resolution 在 drawInMTKView 中每帧更新
    }
};

class AppDelegate : public NS::ApplicationDelegate {
public:
    NS::Window* _pWindow;
    MTK::View* _pMtkView;
    MTL::Device* _pDevice;
    Renderer* _pRenderer;

    virtual void applicationWillFinishLaunching(NS::Notification* pNotification) override {
        NS::Application* pApp = reinterpret_cast<NS::Application*>(pNotification->object());
        pApp->setActivationPolicy(NS::ActivationPolicy::ActivationPolicyRegular);
    }

    virtual void applicationDidFinishLaunching(NS::Notification* pNotification) override {
        CGRect frame = { {100.0, 100.0}, {800.0, 600.0} };

        _pWindow = NS::Window::alloc()->init(
            frame,
            NS::WindowStyleMaskTitled | NS::WindowStyleMaskClosable | NS::WindowStyleMaskResizable | NS::WindowStyleMaskMiniaturizable,
            NS::BackingStoreBuffered,
            false
        );

        _pDevice = MTL::CreateSystemDefaultDevice();
        _pMtkView = MTK::View::alloc()->init(frame, _pDevice);
        _pMtkView->setColorPixelFormat(MTL::PixelFormatBGRA8Unorm);
        _pMtkView->setClearColor(MTL::ClearColor::Make(0.0, 0.0, 0.0, 1.0));

        _pRenderer = new Renderer(_pDevice);
        _pMtkView->setDelegate(_pRenderer);

        _pWindow->setContentView(_pMtkView);
        _pWindow->setTitle(NS::String::string("Metal Rainbow Jellyfish", NS::StringEncoding::UTF8StringEncoding));
        _pWindow->makeKeyAndOrderFront(nullptr);

        NS::Application* pApp = reinterpret_cast<NS::Application*>(pNotification->object());
        pApp->activateIgnoringOtherApps(true);
    }

    virtual bool applicationShouldTerminateAfterLastWindowClosed(NS::Application* pSender) override {
        return true;
    }
};

int main(int argc, char* argv[]) {
    NS::AutoreleasePool* pPool = NS::AutoreleasePool::alloc()->init();
    AppDelegate del;

    NS::Application* pSharedApplication = NS::Application::sharedApplication();
    pSharedApplication->setDelegate(&del);
    pSharedApplication->run();

    pPool->release();
    return 0;
}
