#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <string>
#include <cstdint>

namespace Cogent::AI::ML {

enum class ActivationType : uint8_t {
    Linear  = 0,
    ReLU    = 1,
    Tanh    = 2,
    Sigmoid = 3,
    Softmax = 4
};

struct DenseLayer {
    uint32_t           inDim      = 0;
    uint32_t           outDim     = 0;
    ActivationType     activation = ActivationType::ReLU;
    std::vector<float> weights; // Row-major [outDim * inDim] for SIMD auto-vectorization
    std::vector<float> biases;  // [outDim]
};

struct MLTrainingSample {
    std::vector<float> input;
    std::vector<float> target;
};

struct MLModelMetadata {
    std::string name          = "UnnamedModel";
    uint32_t    paramCount    = 0;
    uint32_t    binaryBytes   = 0;
    float       lastTrainLoss = 0.0f;
    uint32_t    epochsTrained = 0;
};

// ============================================================================
// [PHASE J - v1.0.0-RC] CogentML — 100% Pure Built-In On-Device Neural Network
// ZERO Prompting, ZERO Cloud API, ZERO External Deploy!
// Compact binary .cml format (2..64 KB), SIMD-friendly FP32 inference (<1 us),
// live on-device backpropagation trainer, and game.cpak Runtime compatibility!
// ============================================================================
class NeuralNet {
public:
    NeuralNet() = default;

    // Builds an MLP with Xavier/He deterministic initialization
    void build(const std::string& modelName,
               const std::vector<uint32_t>& layerDims,
               const std::vector<ActivationType>& activations,
               uint32_t seed = 1337u);

    bool isValid() const { return !m_layers.empty(); }

    // Ultra-fast inference (thread-safe when each caller passes its own output/scratch buffers!)
    void forward(const std::vector<float>& input, std::vector<float>& output) const;

    // Convenience argmax helper for Softmax tactical policy outputs
    static int argMax(const std::vector<float>& probs, float* outConfidence = nullptr);

    // Supervised on-device backpropagation trainer (SGD + momentum-free L2 decay, supports MSE & Softmax-CE)
    float trainEpochs(const std::vector<MLTrainingSample>& dataset,
                      uint32_t epochs,
                      float learningRate = 0.03f,
                      std::vector<float>* outLossHistory = nullptr);

    // Single-sample online SGD adaptation (used by PlayAutoOptimizer Predictive Frame-Time ML!)
    float onlineUpdate(const std::vector<float>& input,
                       const std::vector<float>& target,
                       float learningRate = 0.015f);

    // Compact binary .cml serialization (Magic "CML1", 2-64 KB)
    bool saveToFile(const std::string& filepath) const;
    bool loadFromFile(const std::string& filepath);
    bool loadFromMemory(const uint8_t* data, size_t sizeBytes);
    std::vector<uint8_t> serializeToBytes() const;

    // Creates & trains the built-in 6->16->12->4 Tactical NPC Policy model (Patrol/Chase/Flee/Guard)
    static NeuralNet CreateAndTrainDefaultTacticalPolicy(std::vector<float>* outLossHistory = nullptr);

    // Creates & pre-warms the 4->12->8->1 Predictive Frame-Time ML model for PlayAutoOptimizer
    static NeuralNet CreateDefaultFrameTimePredictor();

    uint32_t getInputDim() const { return m_layers.empty() ? 0u : m_layers.front().inDim; }
    uint32_t getOutputDim() const { return m_layers.empty() ? 0u : m_layers.back().outDim; }
    const std::vector<DenseLayer>& getLayers() const { return m_layers; }
    const MLModelMetadata& getMetadata() const { return m_meta; }
    std::string getArchitectureString() const;

private:
    void refreshMetadata();

    std::vector<DenseLayer> m_layers;
    MLModelMetadata         m_meta{};
};

} // namespace Cogent::AI::ML
