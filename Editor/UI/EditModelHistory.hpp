#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>
#include <glm/glm.hpp>

#include "../../Core/Types.hpp"
#include "../../Animation/AnimationClip.hpp"
#include "../../Animation/IKSolver.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// [FIX-115] Atomic 64-Level Undo/Redo History Stack with Smart Drag Coalescing
// Captures complete bone pose matrices, pins, Action/Clip keyframes & SubMesh
// visibility/deletion state so every Auto-IK/FK drag, keyframe, mirror, reset,
// or part edit in "Edit Model" Animation Studio is 100% Undo/Redo-able!
// ============================================================================
struct EditModelHistoryEntry {
    std::string label;
    int         actorId          = -1;
    int         selectedBoneIdx  = -1;
    int         selectedClipIdx  = -1;
    float       previewTime      = 0.0f;
    bool        hasPreviewPose   = false;
    std::vector<glm::mat4> basePoseLocalMatrices;
    std::vector<glm::mat4> currentLocalMatrices;
    std::vector<glm::mat4> skinMatrices;
    std::vector<Cogent::Animation::PinnedBoneTarget> pinnedBones;
    bool        hasClipsSnapshot = false;
    std::vector<Cogent::Animation::AnimationClip> clipsSnapshot;
    std::vector<uint8_t> subMeshVisible;
    std::vector<uint8_t> subMeshRemoved;
};

class EditModelHistoryStack {
public:
    static constexpr size_t kMaxHistoryDepth = 64;

    static EditModelHistoryEntry Capture(
        const std::string& label,
        const GameObject& actor,
        const Cogent::Animation::AnimationController* animController,
        int selectedBoneIdx,
        int selectedClipIdx,
        float previewTime,
        bool hasPreviewPose,
        const std::vector<Cogent::Animation::PinnedBoneTarget>& pinnedBones)
    {
        EditModelHistoryEntry e{};
        e.label           = label;
        e.actorId         = actor.id;
        e.selectedBoneIdx = selectedBoneIdx;
        e.selectedClipIdx = selectedClipIdx;
        e.previewTime     = previewTime;
        e.hasPreviewPose  = hasPreviewPose;
        e.pinnedBones     = pinnedBones;
        e.subMeshVisible  = actor.subMeshVisible;
        e.subMeshRemoved  = actor.subMeshRemoved;

        if (actor.skeleton.enabled && !actor.skeleton.bones.empty()) {
            const size_t nb = actor.skeleton.bones.size();
            e.basePoseLocalMatrices.resize(nb);
            e.currentLocalMatrices.resize(nb);
            for (size_t i = 0; i < nb; ++i) {
                e.basePoseLocalMatrices[i] = actor.skeleton.bones[i].basePoseLocalMatrix;
                e.currentLocalMatrices[i]  = actor.skeleton.bones[i].currentLocalMatrix;
            }
            e.skinMatrices = actor.skeleton.skinMatrices;
        }
        if (animController) {
            e.hasClipsSnapshot = true;
            e.clipsSnapshot    = animController->getClips();
        }
        return e;
    }

    static void Restore(
        const EditModelHistoryEntry& entry,
        GameObject& actor,
        Cogent::Animation::AnimationController* animController,
        int& outSelectedBoneIdx,
        int& outSelectedClipIdx,
        float& outPreviewTime,
        bool& outHasPreviewPose,
        std::vector<glm::mat4>& outPreviewSkinMatrices,
        std::vector<Cogent::Animation::PinnedBoneTarget>& outPinnedBones)
    {
        outSelectedBoneIdx   = entry.selectedBoneIdx;
        outSelectedClipIdx   = entry.selectedClipIdx;
        outPreviewTime       = entry.previewTime;
        outHasPreviewPose    = entry.hasPreviewPose;
        outPinnedBones       = entry.pinnedBones;
        actor.subMeshVisible = entry.subMeshVisible;
        actor.subMeshRemoved = entry.subMeshRemoved;

        if (actor.skeleton.enabled && !actor.skeleton.bones.empty() &&
            entry.currentLocalMatrices.size() == actor.skeleton.bones.size()) {
            const size_t nb = actor.skeleton.bones.size();
            for (size_t i = 0; i < nb; ++i) {
                actor.skeleton.bones[i].basePoseLocalMatrix = entry.basePoseLocalMatrices[i];
                actor.skeleton.bones[i].currentLocalMatrix  = entry.currentLocalMatrices[i];
                actor.skeleton.bones[i].worldPos = glm::vec3(actor.model * glm::vec4(glm::vec3(entry.currentLocalMatrices[i][3]), 1.0f));
            }
            if (!entry.skinMatrices.empty()) {
                actor.skeleton.skinMatrices = entry.skinMatrices;
            } else {
                const size_t nSkin = std::min<size_t>(nb, MAX_SKIN_BONES_PER_ACTOR);
                actor.skeleton.skinMatrices.resize(nSkin, glm::mat4(1.0f));
                for (size_t i = 0; i < nSkin; ++i) {
                    actor.skeleton.skinMatrices[i] = actor.skeleton.bones[i].currentLocalMatrix * actor.skeleton.bones[i].inverseBindMatrix;
                }
            }
            outPreviewSkinMatrices = entry.hasPreviewPose ? actor.skeleton.skinMatrices : std::vector<glm::mat4>{};
        } else {
            outPreviewSkinMatrices.clear();
        }

        if (animController && entry.hasClipsSnapshot) {
            animController->getClips() = entry.clipsSnapshot;
            if (!animController->getClips().empty()) {
                outSelectedClipIdx = std::clamp(outSelectedClipIdx, 0, static_cast<int>(animController->getClips().size()) - 1);
                animController->setActiveClipIndex(outSelectedClipIdx);
            } else {
                outSelectedClipIdx = -1;
            }
        }
    }

    void pushBeforeMutation(EditModelHistoryEntry preState) {
        m_redoStack.clear();
        m_undoStack.push_back(std::move(preState));
        if (m_undoStack.size() > kMaxHistoryDepth) {
            m_undoStack.erase(m_undoStack.begin());
        }
    }

    void beginDrag(EditModelHistoryEntry preDragState) {
        m_pendingDrag    = std::move(preDragState);
        m_hasPendingDrag = true;
        m_dragMutated    = false;
    }

    void markDragMutated() {
        if (m_hasPendingDrag) m_dragMutated = true;
    }

    bool commitDrag() {
        const bool didMutate = m_hasPendingDrag && m_dragMutated;
        if (didMutate) {
            pushBeforeMutation(std::move(m_pendingDrag));
        }
        m_hasPendingDrag = false;
        m_dragMutated    = false;
        return didMutate;
    }

    void cancelDrag() {
        m_hasPendingDrag = false;
        m_dragMutated    = false;
    }

    bool isDragPending() const { return m_hasPendingDrag; }

    bool undo(
        GameObject& actor,
        Cogent::Animation::AnimationController* animController,
        int& selectedBoneIdx,
        int& selectedClipIdx,
        float& previewTime,
        bool& hasPreviewPose,
        std::vector<glm::mat4>& previewSkinMatrices,
        std::vector<Cogent::Animation::PinnedBoneTarget>& pinnedBones,
        std::string* outLabel = nullptr)
    {
        if (m_undoStack.empty()) return false;
        EditModelHistoryEntry target = std::move(m_undoStack.back());
        m_undoStack.pop_back();

        EditModelHistoryEntry redoEntry = Capture(
            target.label, actor, animController,
            selectedBoneIdx, selectedClipIdx, previewTime, hasPreviewPose, pinnedBones);
        m_redoStack.push_back(std::move(redoEntry));
        if (m_redoStack.size() > kMaxHistoryDepth) {
            m_redoStack.erase(m_redoStack.begin());
        }

        if (outLabel) *outLabel = target.label;
        Restore(target, actor, animController,
                selectedBoneIdx, selectedClipIdx, previewTime, hasPreviewPose,
                previewSkinMatrices, pinnedBones);
        return true;
    }

    bool redo(
        GameObject& actor,
        Cogent::Animation::AnimationController* animController,
        int& selectedBoneIdx,
        int& selectedClipIdx,
        float& previewTime,
        bool& hasPreviewPose,
        std::vector<glm::mat4>& previewSkinMatrices,
        std::vector<Cogent::Animation::PinnedBoneTarget>& pinnedBones,
        std::string* outLabel = nullptr)
    {
        if (m_redoStack.empty()) return false;
        EditModelHistoryEntry target = std::move(m_redoStack.back());
        m_redoStack.pop_back();

        EditModelHistoryEntry undoEntry = Capture(
            target.label, actor, animController,
            selectedBoneIdx, selectedClipIdx, previewTime, hasPreviewPose, pinnedBones);
        m_undoStack.push_back(std::move(undoEntry));
        if (m_undoStack.size() > kMaxHistoryDepth) {
            m_undoStack.erase(m_undoStack.begin());
        }

        if (outLabel) *outLabel = target.label;
        Restore(target, actor, animController,
                selectedBoneIdx, selectedClipIdx, previewTime, hasPreviewPose,
                previewSkinMatrices, pinnedBones);
        return true;
    }

    void clear() {
        m_undoStack.clear();
        m_redoStack.clear();
        m_hasPendingDrag = false;
        m_dragMutated    = false;
    }

    bool canUndo() const { return !m_undoStack.empty(); }
    bool canRedo() const { return !m_redoStack.empty(); }
    size_t undoCount() const { return m_undoStack.size(); }
    size_t redoCount() const { return m_redoStack.size(); }
    std::string nextUndoLabel() const { return m_undoStack.empty() ? std::string{} : m_undoStack.back().label; }
    std::string nextRedoLabel() const { return m_redoStack.empty() ? std::string{} : m_redoStack.back().label; }

private:
    std::vector<EditModelHistoryEntry> m_undoStack;
    std::vector<EditModelHistoryEntry> m_redoStack;
    EditModelHistoryEntry m_pendingDrag{};
    bool m_hasPendingDrag = false;
    bool m_dragMutated    = false;
};

} // namespace Cogent::Editor::UI
