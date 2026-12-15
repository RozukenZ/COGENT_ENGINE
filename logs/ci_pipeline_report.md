# COGENT Engine CI/CD Pipeline Report

- **Timestamp**: 2026-12-15 08:43:09
- **Overall Gate**: **GREEN (ALL STAGES PASSED)**

## Pipeline Stages
| Stage | Status | Time (s) | Metrics / Summary |
|-------|--------|----------|-------------------|
| Stage 1: Shader Compile & SPIR-V Embed | **PASS** | 0.82 | Compiled 5 shaders + EmbeddedShaders.cpp synced |
| Stage 2A: Build Debug x64 (4 Targets) | **PASS** | 99.19 | Targets=4, Warnings=1 |
| Stage 2B: Build Release x64 (4 Targets) | **PASS** | 336.63 | Targets=4, Warnings=0 |
| Stage 3: Tier 1 Unit Tests (CTest) | **PASS** | 0.18 | Config=Release, 17 Unit Suites |
| Stage 4: Tier 2 Feature Tests (CTest) | **PASS** | 0.21 | Config=Release, 8 Feature Suites + Scorecard |
| Stage 5 (Debug): Vulkan Integration | **PASS** | 23.06 | Exit=0, VUID=0, Err=0, Suites=20/20, AvgFPS=146.1 |
| Stage 5 (Release): Vulkan Integration | **PASS** | 6.82 | Exit=0, VUID=0, Err=0, Suites=20/20, AvgFPS=295.6 |

---

# COGENT Engine Automated Unit & Feature Test Report

- **Result**: 25/25 PASSED (0 FAILED)
- **Total Execution Time**: 81.65 ms

| Tier | ID | Test Suite | Status | Time (ms) | Verification Metrics |
|------|----|------------|--------|-----------|----------------------|
| UNIT | `U01` | HashedString_xxHash64_FName | **PASS** | 5.64 | RefVec=OK, FlipBits=35/64, Collisions=0/10000, Eq=1 |
| UNIT | `U02` | BinaryAsset_Codecs_CRC32 | **PASS** | 0.14 | CRC32=0xCBF43926, MaxQuatErr=0.0024deg, MaxNrmErr=0.0280deg, FP16Err=0.0e+00 |
| UNIT | `U03` | SAH_BVH_BLAS_TLAS_Refit | **PASS** | 33.30 | Slab=1, Hits=170, Diff=0, MaxErr=0.0e+00, Speedup=173.5x, Refit=1 |
| UNIT | `U04` | SVGF_Weights_And_Moments | **PASS** | 0.01 | Var=0.0890, N=20, wFlat=0.989, wPerp=0.0000, wDepth=0.0000 |
| UNIT | `U05` | RenderGraph_TransientAliasing | **PASS** | 0.01 | SeqSavings=83.3% (1048576/6291456 B), OverlapSafe=1 |
| UNIT | `U06` | GpuBreadcrumbs_RingAndDump | **PASS** | 1.97 | RingCount=64/64, Order=1, Dump=1 |
| UNIT | `U07` | MeshSimplifier_QEM_LOD | **PASS** | 4.61 | In=1984 -> LOD50=992 -> LOD25=496, NaN=0, Degen=0 |
| UNIT | `U08` | SplineSystem_CatmullRom_Mesh | **PASS** | 0.04 | C1=1 (posJ=0.0e+00, tanJ=0.0e+00), Len=20.79m, MeshV=196 |
| UNIT | `U09` | ObjectPool_ZeroAlloc_GenGuard | **PASS** | 0.01 | Val=1, StaleRej=1, DoubleRelRej=1, Allocs=1 |
| UNIT | `U10` | CVarSystem_Parse_Autocomplete | **PASS** | 0.07 | SetOk=1, Cb=1, UnkRej=1, AutoCmp=1 |
| UNIT | `U11` | InputAction_Buffer_Deadzone | **PASS** | 2.65 | DZ=1 (in=0.00,out=0.50), Buf1=1, Buf2=1, Exp=1, JSON=1 |
| UNIT | `U12` | AI_GOAP_UtilityAI_EQS | **PASS** | 0.02 | GOAP=3 steps, Util=Heal(0.85), EQS_Cover=(-2.0,0.0,occ=1) |
| UNIT | `U13` | VirtualCamera_Spring_PhysFOV | **PASS** | 0.01 | FOV50mm=26.991deg, SpringFinal=10.0000, Max=10.0000 (0-overshoot) |
| UNIT | `U14` | Skeleton_AutoMap_And_IK | **PASS** | 0.04 | Avatar=1 (15/15 req, 17 tot), 2BoneErr=0.0e+00, FABRIKErr=1.6e-05 |
| UNIT | `U15` | ShaderStyle_Global_And_Tonemap | **PASS** | 0.00 | Presets=7, GlobalNeutral=1, ACES_Mono=1 (f(50)=1.0000) |
| UNIT | `U16` | AdvancedMaterial_And_PostProcess | **PASS** | 0.01 | Charlie(grazing=0.637 > headon=0.005), ClearCoat=0.85 |
| UNIT | `U17` | RadianceCascades_Intervals_Energy | **PASS** | 0.00 | Int0=[2,8] Int3=[128,512], Furnace=1.0000, OccLeak=0.0000, Bleed=1.89>0.15 |
| FEATURE | `F01` | BinaryAsset_Mmap_Corruption | **PASS** | 15.09 | CMesh=29.8%(mmap=1), BitflipRej=1, CAnim=7.5%(strip=2596) |
| FEATURE | `F02` | VFS_3LayerPriority_Security | **PASS** | 3.03 | Hot20=1, Pak10=1, Disk0=1, TraversalBlocked=1 |
| FEATURE | `F03` | SVGF_1SPP_Denoise_Quality | **PASS** | 2.19 | VarDrop=99.5% (In=0.0678->Out=0.0004), Edge=0.33/0.36, 0NaN=1 |
| FEATURE | `F04` | PrefabSystem_Save_Spawn_Revert | **PASS** | 7.25 | Saved=1, Spawned=10/10, Revert=1 |
| FEATURE | `F05` | SceneSerializer_FullRoundTrip | **PASS** | 5.36 | Saved=1, Loaded=1, Actors=2/2, Match=1 |
| FEATURE | `F06` | EmbeddedShaders_SPIRV_Integrity | **PASS** | 0.19 | ValidSPIRV=21/21 |
| FEATURE | `F07` | RenderGraph_Aliasing_Stress20 | **PASS** | 0.01 | 16-RT FrameGraph: 39.7% VRAM saved (63.0MB -> 38.0MB), Overlaps=0 |
| FEATURE | `F08` | RadianceCascades_ColorBleed_4Casc | **PASS** | 0.00 | MonotonicBilinear=1, FurnaceErr=0.0e+00, Bleed=1.89>0.15, 0NaN=1 |

