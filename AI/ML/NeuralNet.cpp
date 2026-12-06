#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NeuralNet.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <sstream>

namespace Cogent::AI::ML {

namespace {

float RandSigned(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return (static_cast<float>((state >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
}

inline float ApplyActivation(float x, ActivationType act) {
    switch (act) {
        case ActivationType::ReLU:    return (x > 0.0f) ? x : 0.0f;
        case ActivationType::Tanh:    return std::tanh(x);
        case ActivationType::Sigmoid: return 1.0f / (1.0f + std::exp(-std::clamp(x, -18.0f, 18.0f)));
        case ActivationType::Linear:
        case ActivationType::Softmax:
        default:                      return x;
    }
}

inline float ActivationDerivFromOut(float y, ActivationType act) {
    switch (act) {
        case ActivationType::ReLU:    return (y > 0.0f) ? 1.0f : 0.0f;
        case ActivationType::Tanh:    return 1.0f - y * y;
        case ActivationType::Sigmoid: return y * (1.0f - y);
        case ActivationType::Linear:
        case ActivationType::Softmax:
        default:                      return 1.0f;
    }
}

} // namespace

void NeuralNet::build(const std::string& modelName,
                      const std::vector<uint32_t>& layerDims,
                      const std::vector<ActivationType>& activations,
                      uint32_t seed) {
    m_layers.clear();
    m_meta = MLModelMetadata{};
    m_meta.name = modelName;

    if (layerDims.size() < 2) return;
    uint32_t rng = seed ? seed : 1337u;

    for (size_t i = 0; i + 1 < layerDims.size(); ++i) {
        DenseLayer layer{};
        layer.inDim      = layerDims[i];
        layer.outDim     = layerDims[i + 1];
        layer.activation = (i < activations.size()) ? activations[i] : ActivationType::ReLU;
        layer.weights.resize(static_cast<size_t>(layer.outDim) * layer.inDim);
        layer.biases.assign(layer.outDim, 0.0f);

        float scale = std::sqrt(2.0f / static_cast<float>(std::max(1u, layer.inDim + layer.outDim)));
        for (float& w : layer.weights) {
            w = RandSigned(rng) * scale;
        }
        m_layers.push_back(std::move(layer));
    }
    refreshMetadata();
}

void NeuralNet::refreshMetadata() {
    uint32_t params = 0;
    for (const auto& l : m_layers) {
        params += static_cast<uint32_t>(l.weights.size() + l.biases.size());
    }
    m_meta.paramCount  = params;
    m_meta.binaryBytes = 16u + static_cast<uint32_t>(m_layers.size()) * 12u + params * 4u;
}

std::string NeuralNet::getArchitectureString() const {
    if (m_layers.empty()) return "Empty";
    std::ostringstream ss;
    ss << m_layers.front().inDim;
    for (const auto& l : m_layers) {
        ss << " -> " << l.outDim;
    }
    return ss.str();
}

void NeuralNet::forward(const std::vector<float>& input, std::vector<float>& output) const {
    output.clear();
    if (m_layers.empty()) return;

    std::vector<float> bufA(m_layers.front().inDim, 0.0f);
    const size_t copyN = std::min(input.size(), bufA.size());
    for (size_t i = 0; i < copyN; ++i) bufA[i] = input[i];

    std::vector<float> bufB;
    for (const auto& layer : m_layers) {
        bufB.resize(layer.outDim);
        const float* inPtr = bufA.data();
        const uint32_t inD = layer.inDim;

        for (uint32_t o = 0; o < layer.outDim; ++o) {
            const float* wRow = &layer.weights[static_cast<size_t>(o) * inD];
            float sum = layer.biases[o];
            // Tight inner dot-product auto-vectorizes cleanly to SSE2/AVX2 under MSVC /O2!
            for (uint32_t i = 0; i < inD; ++i) {
                sum += wRow[i] * inPtr[i];
            }
            bufB[o] = (layer.activation == ActivationType::Softmax) ? sum : ApplyActivation(sum, layer.activation);
        }

        if (layer.activation == ActivationType::Softmax && !bufB.empty()) {
            float mx = bufB[0];
            for (float v : bufB) if (v > mx) mx = v;
            float sumExp = 0.0f;
            for (float& v : bufB) {
                v = std::exp(std::clamp(v - mx, -30.0f, 30.0f));
                sumExp += v;
            }
            float inv = (sumExp > 1e-8f) ? (1.0f / sumExp) : (1.0f / static_cast<float>(bufB.size()));
            for (float& v : bufB) v *= inv;
        }
        bufA.swap(bufB);
    }
    output = std::move(bufA);
}

int NeuralNet::argMax(const std::vector<float>& probs, float* outConfidence) {
    if (probs.empty()) {
        if (outConfidence) *outConfidence = 0.0f;
        return 0;
    }
    int bestIdx = 0;
    float bestVal = probs[0];
    for (size_t i = 1; i < probs.size(); ++i) {
        if (probs[i] > bestVal) {
            bestVal = probs[i];
            bestIdx = static_cast<int>(i);
        }
    }
    if (outConfidence) *outConfidence = bestVal;
    return bestIdx;
}

float NeuralNet::onlineUpdate(const std::vector<float>& input,
                              const std::vector<float>& target,
                              float learningRate) {
    if (m_layers.empty()) return 0.0f;

    const size_t L = m_layers.size();
    std::vector<std::vector<float>> acts(L + 1);
    acts[0].assign(m_layers.front().inDim, 0.0f);
    for (size_t i = 0; i < std::min(input.size(), acts[0].size()); ++i) acts[0][i] = input[i];

    // Forward pass keeping activations
    for (size_t li = 0; li < L; ++li) {
        const auto& layer = m_layers[li];
        auto& out = acts[li + 1];
        out.resize(layer.outDim);
        const float* inPtr = acts[li].data();
        for (uint32_t o = 0; o < layer.outDim; ++o) {
            const float* wRow = &layer.weights[static_cast<size_t>(o) * layer.inDim];
            float sum = layer.biases[o];
            for (uint32_t i = 0; i < layer.inDim; ++i) sum += wRow[i] * inPtr[i];
            out[o] = (layer.activation == ActivationType::Softmax) ? sum : ApplyActivation(sum, layer.activation);
        }
        if (layer.activation == ActivationType::Softmax && !out.empty()) {
            float mx = out[0];
            for (float v : out) if (v > mx) mx = v;
            float s = 0.0f;
            for (float& v : out) { v = std::exp(std::clamp(v - mx, -30.0f, 30.0f)); s += v; }
            float inv = (s > 1e-8f) ? (1.0f / s) : (1.0f / static_cast<float>(out.size()));
            for (float& v : out) v *= inv;
        }
    }

    // Output layer gradient & loss
    const auto& outAct = acts[L];
    std::vector<float> delta(outAct.size(), 0.0f);
    float loss = 0.0f;

    if (m_layers.back().activation == ActivationType::Softmax) {
        for (size_t o = 0; o < outAct.size(); ++o) {
            float t = (o < target.size()) ? target[o] : 0.0f;
            float p = std::clamp(outAct[o], 1e-6f, 1.0f);
            loss -= t * std::log(p);
            delta[o] = outAct[o] - t; // Clean Softmax + Cross-Entropy derivative!
        }
    } else {
        for (size_t o = 0; o < outAct.size(); ++o) {
            float t = (o < target.size()) ? target[o] : 0.0f;
            float err = outAct[o] - t;
            loss += 0.5f * err * err;
            delta[o] = err * ActivationDerivFromOut(outAct[o], m_layers.back().activation);
        }
    }

    // Backpropagate through hidden layers
    const float weightDecay = 1e-4f;
    for (int li = static_cast<int>(L) - 1; li >= 0; --li) {
        auto& layer = m_layers[li];
        const auto& prevAct = acts[li];
        std::vector<float> prevDelta(layer.inDim, 0.0f);

        for (uint32_t o = 0; o < layer.outDim; ++o) {
            float d = std::clamp(delta[o], -5.0f, 5.0f);
            float* wRow = &layer.weights[static_cast<size_t>(o) * layer.inDim];
            if (li > 0) {
                for (uint32_t i = 0; i < layer.inDim; ++i) {
                    prevDelta[i] += wRow[i] * d;
                }
            }
            for (uint32_t i = 0; i < layer.inDim; ++i) {
                wRow[i] -= learningRate * (d * prevAct[i] + weightDecay * wRow[i]);
            }
            layer.biases[o] -= learningRate * d;
        }

        if (li > 0) {
            const ActivationType prevActType = m_layers[li - 1].activation;
            for (uint32_t i = 0; i < layer.inDim; ++i) {
                prevDelta[i] *= ActivationDerivFromOut(prevAct[i], prevActType);
            }
            delta.swap(prevDelta);
        }
    }

    return loss;
}

float NeuralNet::trainEpochs(const std::vector<MLTrainingSample>& dataset,
                             uint32_t epochs,
                             float learningRate,
                             std::vector<float>* outLossHistory) {
    if (m_layers.empty() || dataset.empty() || epochs == 0) return 0.0f;
    if (outLossHistory) outLossHistory->clear();

    float lastAvgLoss = 0.0f;
    for (uint32_t ep = 0; ep < epochs; ++ep) {
        float lr = learningRate / (1.0f + 0.004f * static_cast<float>(ep));
        float sumLoss = 0.0f;
        for (const auto& sample : dataset) {
            sumLoss += onlineUpdate(sample.input, sample.target, lr);
        }
        lastAvgLoss = sumLoss / static_cast<float>(dataset.size());
        if (outLossHistory) outLossHistory->push_back(lastAvgLoss);
    }

    m_meta.lastTrainLoss = lastAvgLoss;
    m_meta.epochsTrained += epochs;
    return lastAvgLoss;
}

std::vector<uint8_t> NeuralNet::serializeToBytes() const {
    std::vector<uint8_t> bytes;
    bytes.reserve(m_meta.binaryBytes + 64);

    auto writeRaw = [&](const void* ptr, size_t sz) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(ptr);
        bytes.insert(bytes.end(), p, p + sz);
    };

    const char magic[4] = { 'C', 'M', 'L', '1' };
    uint32_t layerCount = static_cast<uint32_t>(m_layers.size());
    uint32_t nameLen    = static_cast<uint32_t>(m_meta.name.size());
    writeRaw(magic, 4);
    writeRaw(&layerCount, sizeof(uint32_t));
    writeRaw(&m_meta.epochsTrained, sizeof(uint32_t));
    writeRaw(&m_meta.lastTrainLoss, sizeof(float));
    writeRaw(&nameLen, sizeof(uint32_t));
    if (nameLen > 0) writeRaw(m_meta.name.data(), nameLen);

    for (const auto& l : m_layers) {
        uint32_t act = static_cast<uint32_t>(l.activation);
        writeRaw(&l.inDim, sizeof(uint32_t));
        writeRaw(&l.outDim, sizeof(uint32_t));
        writeRaw(&act, sizeof(uint32_t));
        writeRaw(l.weights.data(), l.weights.size() * sizeof(float));
        writeRaw(l.biases.data(), l.biases.size() * sizeof(float));
    }
    return bytes;
}

bool NeuralNet::saveToFile(const std::string& filepath) const {
    std::error_code ec;
    auto parent = std::filesystem::path(filepath).parent_path();
    if (!parent.empty()) std::filesystem::create_directories(parent, ec);

    auto bytes = serializeToBytes();
    std::ofstream out(filepath, std::ios::binary);
    if (!out.is_open()) return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

bool NeuralNet::loadFromMemory(const uint8_t* data, size_t sizeBytes) {
    if (!data || sizeBytes < 20) return false;
    if (std::memcmp(data, "CML1", 4) != 0) return false;

    size_t off = 4;
    auto readRaw = [&](void* dst, size_t sz) -> bool {
        if (off + sz > sizeBytes) return false;
        std::memcpy(dst, data + off, sz);
        off += sz;
        return true;
    };

    uint32_t layerCount = 0, epochs = 0, nameLen = 0;
    float lastLoss = 0.0f;
    if (!readRaw(&layerCount, sizeof(uint32_t))) return false;
    if (!readRaw(&epochs, sizeof(uint32_t))) return false;
    if (!readRaw(&lastLoss, sizeof(float))) return false;
    if (!readRaw(&nameLen, sizeof(uint32_t))) return false;
    if (layerCount == 0 || layerCount > 32 || nameLen > 256 || off + nameLen > sizeBytes) return false;

    std::string nm(reinterpret_cast<const char*>(data + off), nameLen);
    off += nameLen;

    std::vector<DenseLayer> loaded;
    loaded.reserve(layerCount);
    for (uint32_t i = 0; i < layerCount; ++i) {
        DenseLayer l{};
        uint32_t act = 0;
        if (!readRaw(&l.inDim, sizeof(uint32_t))) return false;
        if (!readRaw(&l.outDim, sizeof(uint32_t))) return false;
        if (!readRaw(&act, sizeof(uint32_t))) return false;
        if (l.inDim == 0 || l.outDim == 0 || l.inDim > 2048 || l.outDim > 2048) return false;
        l.activation = static_cast<ActivationType>(act);
        l.weights.resize(static_cast<size_t>(l.outDim) * l.inDim);
        l.biases.resize(l.outDim);
        if (!readRaw(l.weights.data(), l.weights.size() * sizeof(float))) return false;
        if (!readRaw(l.biases.data(), l.biases.size() * sizeof(float))) return false;
        loaded.push_back(std::move(l));
    }

    m_layers = std::move(loaded);
    m_meta.name = nm;
    m_meta.epochsTrained = epochs;
    m_meta.lastTrainLoss = lastLoss;
    refreshMetadata();
    return true;
}

bool NeuralNet::loadFromFile(const std::string& filepath) {
    std::ifstream in(filepath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    std::streamsize sz = in.tellg();
    if (sz <= 0) return false;
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) return false;
    return loadFromMemory(buf.data(), buf.size());
}

NeuralNet NeuralNet::CreateAndTrainDefaultTacticalPolicy(std::vector<float>* outLossHistory) {
    // 6 inputs: [distToTargetNorm(0..1), seesTarget(0/1), hearsTarget(0/1), health(0..1), alliesNear(0..1), homeDistNorm(0..1)]
    // 4 outputs (Softmax): [0=PATROL, 1=CHASE, 2=FLEE, 3=GUARD]
    NeuralNet net;
    net.build("TacticalPolicy_v1", { 6, 16, 12, 4 },
              { ActivationType::ReLU, ActivationType::ReLU, ActivationType::Softmax }, 2026u);

    std::vector<MLTrainingSample> ds;
    ds.reserve(240);
    uint32_t rng = 9001u;
    auto rand01 = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8) & 0xFFFFu) / 65535.0f;
    };

    // Synthesize 240 balanced tactical scenarios covering Patrol, Chase, Flee, and Guard!
    for (int i = 0; i < 240; ++i) {
        float dist   = rand01();
        float sees   = (dist < 0.65f && rand01() > 0.35f) ? 1.0f : 0.0f;
        float hears  = (dist < 0.35f) ? 1.0f : 0.0f;
        float health = rand01();
        float allies = rand01();
        float homeD  = rand01();

        int label = 0; // Patrol
        if ((sees > 0.5f || hears > 0.5f) && health < 0.32f && allies < 0.5f) {
            label = 2; // FLEE (low HP, isolated, threat detected!)
        } else if ((sees > 0.5f || hears > 0.5f) && health >= 0.30f) {
            label = 1; // CHASE / ENGAGE (healthy & target detected!)
        } else if (homeD > 0.72f && sees < 0.5f) {
            label = 3; // GUARD / RETURN TO POST
        } else {
            label = 0; // PATROL
        }

        std::vector<float> target(4, 0.0f);
        target[label] = 1.0f;
        ds.push_back({ { dist, sees, hears, health, allies, homeD }, target });
    }

    net.trainEpochs(ds, 160u, 0.045f, outLossHistory);
    return net;
}

NeuralNet NeuralNet::CreateDefaultFrameTimePredictor() {
    // 4 inputs: [totalObjects/5000, visibleRatio, drawCalls/500, prevFrameMs/33.3]
    // 1 output: predictedFrameMs / 33.3 (Linear)
    NeuralNet net;
    net.build("FrameTimePredictor_v1", { 4, 12, 8, 1 },
              { ActivationType::Tanh, ActivationType::Tanh, ActivationType::Linear }, 4242u);

    std::vector<MLTrainingSample> ds;
    ds.reserve(64);
    for (int i = 0; i < 64; ++i) {
        float objN = static_cast<float>(i % 8) / 7.0f;
        float visR = 0.2f + 0.8f * static_cast<float>((i / 8) % 8) / 7.0f;
        float dcN  = objN * visR * 0.6f + 0.05f;
        float prev = std::clamp(0.18f + 0.45f * dcN + 0.20f * objN * visR, 0.1f, 1.5f);
        ds.push_back({ { objN, visR, dcN, prev }, { prev } });
    }
    net.trainEpochs(ds, 60u, 0.03f, nullptr);
    return net;
}

} // namespace Cogent::AI::ML
