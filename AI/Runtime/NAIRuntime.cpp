#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NAIRuntime.hpp"
#include <iostream>
#include <cstring>

namespace Cogent::AI::Runtime {

    bool CogentMLBackend::LoadModel(const std::string& modelPath, TensorPrecision precision) {
        m_precision = precision;
        if (m_net.isValid()) return true;
        return m_net.loadFromFile(modelPath);
    }

    bool CogentMLBackend::ExecuteAsync(const std::vector<TensorData>& inputs, std::vector<TensorData>& outputs) {
        if (!m_net.isValid() || inputs.empty() || !inputs[0].data) return false;

        const size_t inCount = inputs[0].sizeBytes / sizeof(float);
        const float* inPtr = reinterpret_cast<const float*>(inputs[0].data);
        std::vector<float> inVec(inPtr, inPtr + inCount);
        std::vector<float> outVec;
        m_net.forward(inVec, outVec);

        if (!outputs.empty() && outputs[0].data && !outVec.empty()) {
            const size_t maxFloats = outputs[0].sizeBytes / sizeof(float);
            const size_t copyCount = std::min(maxFloats, outVec.size());
            std::memcpy(outputs[0].data, outVec.data(), copyCount * sizeof(float));
        }
        return true;
    }

    void NAIRuntime::Initialize() {
        std::cout << "[NAI] Runtime Initialized. CogentML Native Pure-ML Engine Online (0 Prompting / 0 External Deploy).\n";
    }

    void NAIRuntime::Shutdown() {
        _activeModels.clear();
        std::cout << "[NAI] Runtime Shutdown.\n";
    }

    bool NAIRuntime::RegisterModel(const std::string& modelName, std::shared_ptr<IInferenceBackend> backend, TensorPrecision precision) {
        if (!backend || !backend->LoadModel(modelName, precision)) {
            std::cerr << "[NAI] Failed to load model: " << modelName << "\n";
            return false;
        }
        _activeModels[modelName] = backend;

        std::string precStr = (precision == TensorPrecision::FP16) ? "FP16" : ((precision == TensorPrecision::INT8) ? "INT8" : "FP32");
        std::cout << "[NAI] Model Registered: " << modelName << " [" << backend->GetBackendName() << "] Precision: " << precStr << "\n";
        return true;
    }

    void NAIRuntime::SubmitInference(std::shared_ptr<InferenceRequest> request) {
        std::lock_guard lock(_queueMutex);
        _requestQueue.push(request);
    }

    void NAIRuntime::FlushQueue() {
        auto& jobSystem = Threading::JobSystem::Get();

        std::lock_guard lock(_queueMutex);
        while (!_requestQueue.empty()) {
            auto request = _requestQueue.front();
            _requestQueue.pop();

            auto it = _activeModels.find(request->modelName);
            if (it == _activeModels.end()) {
                std::cerr << "[NAI] Warning: Requested model not loaded -> " << request->modelName << "\n";
                continue;
            }

            auto backend = it->second;
            if (jobSystem.IsInitialized()) {
                jobSystem.Execute([this, backend, request]() {
                    backend->ExecuteAsync(request->inputs, request->outputs);
                    backend->Synchronize();
                    request->isCompleted = true;
                    _totalExecutions.fetch_add(1, std::memory_order_relaxed);
                });
            } else {
                backend->ExecuteAsync(request->inputs, request->outputs);
                backend->Synchronize();
                request->isCompleted = true;
                _totalExecutions.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
}
