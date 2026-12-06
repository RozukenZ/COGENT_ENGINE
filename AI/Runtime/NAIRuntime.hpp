#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <memory>
#include <unordered_map>
#include <mutex>
#include <queue>
#include <atomic>
#include "IInferenceBackend.hpp"
#include "../ML/NeuralNet.hpp"
#include "../../Core/Threading/JobSystem.hpp"

namespace Cogent::AI::Runtime {

    struct InferenceRequest {
        std::string modelName;
        std::vector<TensorData> inputs;
        std::vector<TensorData> outputs;
        bool isCompleted = false;
    };

    // [PHASE J - v1.0.0-RC] Concrete Pure On-Device CogentML Inference Backend (Zero External DLL / Zero Deploy!)
    class CogentMLBackend : public IInferenceBackend {
    public:
        CogentMLBackend() = default;
        explicit CogentMLBackend(const Cogent::AI::ML::NeuralNet& prebuiltNet) : m_net(prebuiltNet) {}

        bool LoadModel(const std::string& modelPath, TensorPrecision precision) override;
        bool ExecuteAsync(const std::vector<TensorData>& inputs, std::vector<TensorData>& outputs) override;
        void Synchronize() override {}
        std::string GetBackendName() const override { return "CogentML Native SIMD (.cml)"; }

        Cogent::AI::ML::NeuralNet& GetNet() { return m_net; }
        const Cogent::AI::ML::NeuralNet& GetNet() const { return m_net; }

    private:
        Cogent::AI::ML::NeuralNet m_net;
        TensorPrecision           m_precision = TensorPrecision::FP32;
    };

    class NAIRuntime {
    public:
        static NAIRuntime& Get() {
            static NAIRuntime instance;
            return instance;
        }

        void Initialize();
        void Shutdown();

        // Register a model with a specific backend (CogentML Native SIMD .cml, or future external backend)
        bool RegisterModel(const std::string& modelName, std::shared_ptr<IInferenceBackend> backend, TensorPrecision precision);

        // Submit inference to the async queue
        void SubmitInference(std::shared_ptr<InferenceRequest> request);

        // Processes all queued requests via CTS JobSystem
        void FlushQueue();

        uint64_t GetTotalExecutions() const { return _totalExecutions.load(std::memory_order_relaxed); }

    private:
        NAIRuntime() = default;

        std::unordered_map<std::string, std::shared_ptr<IInferenceBackend>> _activeModels;
        std::queue<std::shared_ptr<InferenceRequest>> _requestQueue;
        std::mutex _queueMutex;
        std::atomic<uint64_t> _totalExecutions{0};
    };
}
