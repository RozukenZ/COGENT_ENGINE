#include "Streamer.hpp"
#include "../../Core/Threading/JobSystem.hpp"
#include <algorithm>
#include <iostream>

namespace Cogent {
    namespace Resources {

        Streamer::Streamer(GraphicsDevice& device) : device(device) {
        }

        Streamer::~Streamer() {
            // [FIX] Wait for in-flight JobSystem workers capturing [this] before destroying queueMutex/resources (prevents UAF!)
            // [OLD BUG] Destroyed Streamer immediately while async loadCPU jobs could still lock this->queueMutex:
            Threading::JobSystem::Get().WaitAll();

            // Ensure all resources are unloaded or handles released
            std::lock_guard<std::mutex> lock(queueMutex);
            for (auto& res : resources) {
                if (res && res->state == StreamingState::RESIDENT) {
                    res->unload();
                }
            }
            resources.clear();
            loadQueue.clear();
            uploadQueue.clear();
        }

        void Streamer::registerResource(std::shared_ptr<StreamableResource> resource) {
            std::lock_guard<std::mutex> lock(queueMutex);
            resources.push_back(resource);
        }

        void Streamer::requestLoad(std::shared_ptr<StreamableResource> resource) {
            // [OLD BUG] Checked resource->state == UNLOADED outside queueMutex (TOCTOU race):
            // if (resource->state == StreamingState::UNLOADED) {
            //     std::lock_guard<std::mutex> lock(queueMutex);
            //     resource->state = StreamingState::PENDING_LOAD;
            //     loadQueue.push_back(resource);
            // }
            if (!resource) return;
            std::lock_guard<std::mutex> lock(queueMutex);
            if (resource->state == StreamingState::UNLOADED) {
                resource->state = StreamingState::PENDING_LOAD;
                loadQueue.push_back(resource);
            }
        }

        void Streamer::update(const glm::vec3& cameraPos, float deltaTime) {
            updatePriorities(cameraPos);
            processQueues();
            // unloadUnused(); // Optional: Implement unload logic based on timer
        }

        void Streamer::updatePriorities(const glm::vec3& cameraPos) {
            // Simple priority update based on last used time (LRU) or specific game logic
            // For now, sorting queue by priority is good enough.
            // We could verify distance here if resources had world positions attached.
            
            std::lock_guard<std::mutex> lock(queueMutex);
            std::sort(loadQueue.begin(), loadQueue.end(), [](const auto& a, const auto& b) {
                return a->priority > b->priority;
            });
        }

        void Streamer::processQueues() {
            // 1. Check for Pending Loads -> Dispatch to JobSystem
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                if (!loadQueue.empty()) {
                    auto res = loadQueue.front();
                    
                    // Only dispatch if not already processed
                    if (res->state == StreamingState::PENDING_LOAD) {
                        res->state = StreamingState::LOADING; 
                        
                        Threading::JobSystem::Get().Execute([this, res]() {
                            res->loadCPU();
                            
                            std::lock_guard<std::mutex> lock(queueMutex);
                            // [OLD BUG] Checked `res->state == LOADING` even though Texture::loadCPU() already set `state = LOADED_CPU`!
                            // That caused uploadQueue.push_back(res) to NEVER execute!
                            // if (res->state == StreamingState::LOADING) { // Check if cancelled
                            //     res->state = StreamingState::LOADED_CPU;
                            //     uploadQueue.push_back(res);
                            // }
                            if (res->state == StreamingState::LOADING || res->state == StreamingState::LOADED_CPU) {
                                res->state = StreamingState::LOADED_CPU;
                                uploadQueue.push_back(res);
                            }
                        });
                        
                        loadQueue.pop_front();
                    }
                }
            }

            // 2. Check for Uploads -> Execute on Main Thread OUTSIDE queueMutex so workers aren't stalled during GPU transfer!
            // [OLD BUG] Held queueMutex across blocking res->uploadGPU(device):
            // {
            //     std::lock_guard<std::mutex> lock(queueMutex);
            //     if (!uploadQueue.empty()) {
            //         auto res = uploadQueue.front();
            //         if (res->state == StreamingState::LOADED_CPU) {
            //             res->uploadGPU(device);
            //             if (res->state != StreamingState::RESIDENT) res->state = StreamingState::RESIDENT;
            //             uploadQueue.pop_front();
            //         }
            //     }
            // }
            std::shared_ptr<StreamableResource> toUpload;
            {
                std::lock_guard<std::mutex> lock(queueMutex);
                if (!uploadQueue.empty()) {
                    toUpload = uploadQueue.front();
                    uploadQueue.pop_front();
                }
            }
            if (toUpload && toUpload->state == StreamingState::LOADED_CPU) {
                toUpload->uploadGPU(device);
                std::lock_guard<std::mutex> lock(queueMutex);
                if (toUpload->state != StreamingState::RESIDENT) {
                    toUpload->state = StreamingState::RESIDENT;
                }
            }
        }
        
        void Streamer::unloadUnused() {
            // Placeholder logic
        }
    }
}
