# COGENT Engine CI/CD Pipeline Report

- **Timestamp**: 2026-12-16 08:10:43
- **Overall Gate**: **GREEN (ALL STAGES PASSED)**

## Pipeline Stages
| Stage | Status | Time (s) | Metrics / Summary |
|-------|--------|----------|-------------------|
| Stage 1: Shader Compile & SPIR-V Embed | **PASS** | 1.5 | Compiled 9 shaders + EmbeddedShaders.cpp synced |
| Stage 2A: Build Debug x64 (4 Targets) | **PASS** | 91.07 | Targets=4, Warnings=1 |
| Stage 2B: Build Release x64 (4 Targets) | **PASS** | 136.75 | Targets=4, Warnings=0 |
| Stage 3: Tier 1 Unit Tests (CTest) | **PASS** | 0.16 | Config=Release, 25 Unit Suites |
| Stage 4: Tier 2 Feature Tests (CTest) | **PASS** | 0.3 | Config=Release, 16 Feature Suites + Scorecard |
| Stage 5 (Debug): Vulkan Integration | **PASS** | 23.07 | Exit=0, VUID=0, Err=0, Suites=28/28, AvgFPS=148.4 |
| Stage 5 (Release): Vulkan Integration | **PASS** | 6.82 | Exit=0, VUID=0, Err=0, Suites=28/28, AvgFPS=277.6 |

---

# COGENT Engine Automated Unit & Feature Test Report

- **Result**: 41/41 PASSED (0 FAILED)
- **Total Execution Time**: 125.43 ms

| Tier | ID | Test Suite | Status | Time (ms) | Verification Metrics |
|------|----|------------|--------|-----------|----------------------|
| UNIT | `U01` | HashedString_xxHash64_FName | **PASS** | 5.39 | RefVec=OK, FlipBits=35/64, Collisions=0/10000, Eq=1 |
| UNIT | `U02` | BinaryAsset_Codecs_CRC32 | **PASS** | 0.13 | CRC32=0xCBF43926, MaxQuatErr=0.0024deg, MaxNrmErr=0.0280deg, FP16Err=0.0e+00 |
| UNIT | `U03` | SAH_BVH_BLAS_TLAS_Refit | **PASS** | 32.54 | Slab=1, Hits=170, Diff=0, MaxErr=0.0e+00, Speedup=164.1x, Refit=1 |
| UNIT | `U04` | SVGF_Weights_And_Moments | **PASS** | 0.03 | Var=0.0890, N=20, wFlat=0.989, wPerp=0.0000, wDepth=0.0000 |
| UNIT | `U05` | RenderGraph_TransientAliasing | **PASS** | 0.01 | SeqSavings=83.3% (1048576/6291456 B), OverlapSafe=1 |
| UNIT | `U06` | GpuBreadcrumbs_RingAndDump | **PASS** | 1.98 | RingCount=64/64, Order=1, Dump=1 |
| UNIT | `U07` | MeshSimplifier_QEM_LOD | **PASS** | 5.06 | In=1984 -> LOD50=992 -> LOD25=496, NaN=0, Degen=0 |
| UNIT | `U08` | SplineSystem_CatmullRom_Mesh | **PASS** | 0.06 | C1=1 (posJ=0.0e+00, tanJ=0.0e+00), Len=20.79m, MeshV=196 |
| UNIT | `U09` | ObjectPool_ZeroAlloc_GenGuard | **PASS** | 0.02 | Val=1, StaleRej=1, DoubleRelRej=1, Allocs=1 |
| UNIT | `U10` | CVarSystem_Parse_Autocomplete | **PASS** | 0.10 | SetOk=1, Cb=1, UnkRej=1, AutoCmp=1 |
| UNIT | `U11` | InputAction_Buffer_Deadzone | **PASS** | 3.99 | DZ=1 (in=0.00,out=0.50), Buf1=1, Buf2=1, Exp=1, JSON=1 |
| UNIT | `U12` | AI_GOAP_UtilityAI_EQS | **PASS** | 0.03 | GOAP=3 steps, Util=Heal(0.85), EQS_Cover=(-2.0,0.0,occ=1) |
| UNIT | `U13` | VirtualCamera_Spring_PhysFOV | **PASS** | 0.00 | FOV50mm=26.991deg, SpringFinal=10.0000, Max=10.0000 (0-overshoot) |
| UNIT | `U14` | Skeleton_AutoMap_And_IK | **PASS** | 0.04 | Avatar=1 (15/15 req, 17 tot), 2BoneErr=0.0e+00, FABRIKErr=1.6e-05 |
| UNIT | `U15` | ShaderStyle_Global_And_Tonemap | **PASS** | 0.00 | Presets=7, GlobalNeutral=1, ACES_Mono=1 (f(50)=1.0000) |
| UNIT | `U16` | AdvancedMaterial_And_PostProcess | **PASS** | 0.01 | Charlie(grazing=0.637 > headon=0.005), ClearCoat=0.85 |
| UNIT | `U17` | RadianceCascades_Intervals_Energy | **PASS** | 0.00 | Int0=[2,8] Int3=[128,512], Furnace=1.0000, OccLeak=0.0000, Bleed=1.89>0.15 |
| UNIT | `U18` | ReSTIR_WRS_128Lights_Unbiased | **PASS** | 4.29 | GT=31.61, WRSBias=0.08% (<3%), ReuseBias=0.72%, VarDrop=74.2%, 0NaN=1 |
| UNIT | `U19` | PathTracer_MIS_RR_Furnace | **PASS** | 0.91 | Furnace=1.0000 (~1.0), RRBias=0.18% (GT=3.33/Est=3.34), MIS_Err=0.0e+00, 0NaN=1 |
| UNIT | `U20` | SVO_SDFGI_ConeMath_And_SdBox | **PASS** | 0.00 | SdBox(Surf=0.00,In=-1.00,Out=1.50), D(1)=2.00, Mip=3.00 |
| UNIT | `U21` | WFC_ShannonEntropy_AC3_Bitmask | **PASS** | 0.06 | H(8)=2.0794(ln8=2.0794), H(1)=0.00, H(skew)=0.5623, Rot=1, AC3Prune=1, ContraDet=1 |
| UNIT | `U22` | MarchingCubes_IsoInterp_Tables_Normals | **PASS** | 0.01 | Tables256=1(Tris=820), Interp(x=1.00,Safe=1), GradDot=1.00000 |
| UNIT | `U23` | ProceduralNoise_Bridson_Thermal_Worley | **PASS** | 0.92 | Bridson(N=114,MinD=1.502m>=1.5,Viol=0), Thermal(2.60->1.37,Mono=1,dM=3.3e-05), Warp=0.38 |
| UNIT | `U24` | TreeGenerator_PipeModel_LSystem_SpaceCol | **PASS** | 0.01 | Pipe(r=0.2427==0.2427), LSystem(len2=61,bal=0), SpaceColDir=(0.00,0.00,1.00) |
| UNIT | `U25` | Tilemap2D_Blob47LUT_Projections | **PASS** | 0.01 | BlobLUT(Unique=47/47,Iso0=0,Full255=46), DiagGuard=1, ProjInv3Modes=1 |
| FEATURE | `F01` | BinaryAsset_Mmap_Corruption | **PASS** | 12.65 | CMesh=29.8%(mmap=1), BitflipRej=1, CAnim=7.5%(strip=2596) |
| FEATURE | `F02` | VFS_3LayerPriority_Security | **PASS** | 3.02 | Hot20=1, Pak10=1, Disk0=1, TraversalBlocked=1 |
| FEATURE | `F03` | SVGF_1SPP_Denoise_Quality | **PASS** | 2.04 | VarDrop=99.5% (In=0.0678->Out=0.0004), Edge=0.33/0.36, 0NaN=1 |
| FEATURE | `F04` | PrefabSystem_Save_Spawn_Revert | **PASS** | 6.54 | Saved=1, Spawned=10/10, Revert=1 |
| FEATURE | `F05` | SceneSerializer_FullRoundTrip | **PASS** | 5.90 | Saved=1, Loaded=1, Actors=2/2, Match=1 |
| FEATURE | `F06` | EmbeddedShaders_SPIRV_Integrity | **PASS** | 0.23 | ValidSPIRV=24/24 |
| FEATURE | `F07` | RenderGraph_Aliasing_Stress20 | **PASS** | 0.01 | 16-RT FrameGraph: 39.7% VRAM saved (63.0MB -> 38.0MB), Overlaps=0 |
| FEATURE | `F08` | RadianceCascades_ColorBleed_4Casc | **PASS** | 0.00 | MonotonicBilinear=1, FurnaceErr=0.0e+00, Bleed=1.89>0.15, 0NaN=1 |
| FEATURE | `F09` | ReSTIR_SpatialTemporal_MClamp | **PASS** | 4.33 | SafeZero=1, MClamp=21<=21, W=1.62, Bias=0.72%, VarDrop=74.2% |
| FEATURE | `F10` | PathTracer_CornellBox_SAHBVH | **PASS** | 0.84 | 16-SPP SAH-BVH Cornell: RedBleed=0.204, GreenBleed=0.089, Furnace=1.000, 0NaN=1 |
| FEATURE | `F11` | SVO_64Cube_SDFGI_DFAO | **PASS** | 7.31 | 64^3 SVO=35833 (88.7% sparse), SdfErr=0.000<=0.25, DFAO(Corner=0.13/Open=1.00), RedGI=0.78 |
| FEATURE | `F12` | WFC_Dungeon16x16_Topology_Mesh | **PASS** | 7.70 | 3x 16x16 Presets: Contra=0, Edges=480/100%, MaxSolve=0.32ms(<20ms), Walk=251, Tris=17760, BadMesh=0 |
| FEATURE | `F13` | MarchingCubes_32Cube_Sphere_Cave_Mesh | **PASS** | 13.35 | Sphere32^3(RadErr=0.0076m<=0.05,Wind=0.9995), 3xCave(Tris=10916,Max=4.4ms), Bad=0 |
| FEATURE | `F14` | Terrain_WarpedCanyon_Thermal_Foliage | **PASS** | 5.48 | Canyon65^2(dH=15.8m,Slope=6.43->1.16,Mono=1), BridsonFoliage(N=64,Viol=0) |
| FEATURE | `F15` | TreeGenerator_SpaceCol120_LSystem_Mesh | **PASS** | 0.38 | SpaceCol120(Br=87>30,r=0.21->0.032,Mono=1,Tris=1438), LSys(Br=74,Tris=1832), Bad=0 |
| FEATURE | `F16` | Tilemap2D_AutoTile_Grid_Mesh_RoundTrip | **PASS** | 0.03 | AutoTile(Int=46==46,Iso=0==0,Inner=45!=46), 3ModesMesh(HexTris=276,Bad=0) |

