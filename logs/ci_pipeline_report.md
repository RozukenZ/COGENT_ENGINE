# COGENT Engine CI/CD Pipeline Report

- **Timestamp**: 2026-12-22 16:49:03
- **Overall Gate**: **GREEN (ALL STAGES PASSED)**

## Pipeline Stages
| Stage | Status | Time (s) | Metrics / Summary |
|-------|--------|----------|-------------------|
| Stage 1: Shader Compile & SPIR-V Embed | **PASS** | 2.15 | Compiled 15 shaders + EmbeddedShaders.cpp synced |
| Stage 2A: Build Debug x64 (4 Targets) | **PASS** | 150.84 | Targets=4, Warnings=2 |
| Stage 2B: Build Release x64 (4 Targets) | **PASS** | 222.91 | Targets=4, Warnings=0 |
| Stage 3: Tier 1 Unit Tests (CTest) | **PASS** | 1.33 | Config=Release, 63 Unit Suites |
| Stage 4: Tier 2 Feature Tests (CTest) | **PASS** | 4.83 | Config=Release, 54 Feature Suites + Scorecard |
| Stage 5 (Debug): Vulkan Integration | **PASS** | 31.46 | Exit=0, VUID=0, Err=0, Suites=66/66, AvgFPS=129.9 |
| Stage 5 (Release): Vulkan Integration | **PASS** | 9.02 | Exit=0, VUID=0, Err=0, Suites=66/66, AvgFPS=263.4 |

---

# COGENT Engine Automated Unit & Feature Test Report

- **Result**: 117/117 PASSED (0 FAILED)
- **Total Execution Time**: 2854.78 ms

| Tier | ID | Test Suite | Status | Time (ms) | Verification Metrics |
|------|----|------------|--------|-----------|----------------------|
| UNIT | `U01` | HashedString_xxHash64_FName | **PASS** | 6.86 | RefVec=OK, FlipBits=35/64, Collisions=0/10000, Eq=1 |
| UNIT | `U02` | BinaryAsset_Codecs_CRC32 | **PASS** | 0.17 | CRC32=0xCBF43926, MaxQuatErr=0.0024deg, MaxNrmErr=0.0280deg, FP16Err=0.0e+00 |
| UNIT | `U03` | SAH_BVH_BLAS_TLAS_Refit | **PASS** | 34.06 | Slab=1, Hits=170, Diff=0, MaxErr=0.0e+00, Speedup=176.9x, Refit=1 |
| UNIT | `U04` | SVGF_Weights_And_Moments | **PASS** | 0.01 | Var=0.0890, N=20, wFlat=0.989, wPerp=0.0000, wDepth=0.0000 |
| UNIT | `U05` | RenderGraph_TransientAliasing | **PASS** | 0.04 | SeqSavings=83.3% (1048576/6291456 B), OverlapSafe=1 |
| UNIT | `U06` | GpuBreadcrumbs_RingAndDump | **PASS** | 2.00 | RingCount=64/64, Order=1, Dump=1 |
| UNIT | `U07` | MeshSimplifier_QEM_LOD | **PASS** | 4.44 | In=1984 -> LOD50=992 -> LOD25=496, NaN=0, Degen=0 |
| UNIT | `U08` | SplineSystem_CatmullRom_Mesh | **PASS** | 0.05 | C1=1 (posJ=0.0e+00, tanJ=0.0e+00), Len=20.79m, MeshV=196 |
| UNIT | `U09` | ObjectPool_ZeroAlloc_GenGuard | **PASS** | 0.01 | Val=1, StaleRej=1, DoubleRelRej=1, Allocs=1 |
| UNIT | `U10` | CVarSystem_Parse_Autocomplete | **PASS** | 0.06 | SetOk=1, Cb=1, UnkRej=1, AutoCmp=1 |
| UNIT | `U11` | InputAction_Buffer_Deadzone | **PASS** | 2.56 | DZ=1 (in=0.00,out=0.50), Buf1=1, Buf2=1, Exp=1, JSON=1 |
| UNIT | `U12` | AI_GOAP_UtilityAI_EQS | **PASS** | 0.02 | GOAP=3 steps, Util=Heal(0.85), EQS_Cover=(-2.0,0.0,occ=1) |
| UNIT | `U13` | VirtualCamera_Spring_PhysFOV | **PASS** | 0.01 | FOV50mm=26.991deg, SpringFinal=10.0000, Max=10.0000 (0-overshoot) |
| UNIT | `U14` | Skeleton_AutoMap_And_IK | **PASS** | 0.07 | Avatar=1 (15/15 req, 17 tot), 2BoneErr=0.0e+00, FABRIKErr=1.6e-05 |
| UNIT | `U15` | ShaderStyle_Global_And_Tonemap | **PASS** | 0.01 | Presets=7, GlobalNeutral=1, ACES_Mono=1 (f(50)=1.0000) |
| UNIT | `U16` | AdvancedMaterial_And_PostProcess | **PASS** | 0.01 | Charlie(grazing=0.637 > headon=0.005), ClearCoat=0.85 |
| UNIT | `U17` | RadianceCascades_Intervals_Energy | **PASS** | 0.01 | Int0=[2,8] Int3=[128,512], Furnace=1.0000, OccLeak=0.0000, Bleed=1.89>0.15 |
| UNIT | `U18` | ReSTIR_WRS_128Lights_Unbiased | **PASS** | 4.46 | GT=31.61, WRSBias=0.08% (<3%), ReuseBias=0.72%, VarDrop=74.2%, 0NaN=1 |
| UNIT | `U19` | PathTracer_MIS_RR_Furnace | **PASS** | 0.85 | Furnace=1.0000 (~1.0), RRBias=0.18% (GT=3.33/Est=3.34), MIS_Err=0.0e+00, 0NaN=1 |
| UNIT | `U20` | SVO_SDFGI_ConeMath_And_SdBox | **PASS** | 0.01 | SdBox(Surf=0.00,In=-1.00,Out=1.50), D(1)=2.00, Mip=3.00 |
| UNIT | `U21` | WFC_ShannonEntropy_AC3_Bitmask | **PASS** | 0.05 | H(8)=2.0794(ln8=2.0794), H(1)=0.00, H(skew)=0.5623, Rot=1, AC3Prune=1, ContraDet=1 |
| UNIT | `U22` | MarchingCubes_IsoInterp_Tables_Normals | **PASS** | 0.01 | Tables256=1(Tris=820), Interp(x=1.00,Safe=1), GradDot=1.00000 |
| UNIT | `U23` | ProceduralNoise_Bridson_Thermal_Worley | **PASS** | 0.93 | Bridson(N=114,MinD=1.502m>=1.5,Viol=0), Thermal(2.60->1.37,Mono=1,dM=3.3e-05), Warp=0.38 |
| UNIT | `U24` | TreeGenerator_PipeModel_LSystem_SpaceCol | **PASS** | 0.01 | Pipe(r=0.2427==0.2427), LSystem(len2=61,bal=0), SpaceColDir=(0.00,0.00,1.00) |
| UNIT | `U25` | Tilemap2D_Blob47LUT_Projections | **PASS** | 0.02 | BlobLUT(Unique=47/47,Iso0=0,Full255=46), DiagGuard=1, ProjInv3Modes=1 |
| UNIT | `U26` | Physics2D_SAT_OneWay_Raycast_CircleCast | **PASS** | 0.01 | SAT(pen=0.20,Sep=1,RotC=1), Ray=4.50m(exp=4.5), CircCast=4.00m(exp=4.0) |
| UNIT | `U27` | Lighting2D_VisibilityPoly_RaySeg_Atten | **PASS** | 0.01 | RaySeg(t=3.00==3.0), Atten(0=2.00,Mid=1.00,Back=0.00,Out=0.00), PIP=1 |
| UNIT | `U28` | Camera2D_PixelSnap_Parallax_Confine | **PASS** | 0.01 | Snap16=(1.2500,2.8125,err=0.0000px,View=1), Par0.25=(2.50,1.00), Room=(6.0,-3.0) |
| UNIT | `U29` | MSDF_Median_CornerSharpness_And_I18n | **PASS** | 0.05 | Med=1, 4Corners(MSDF=0.0000tx<0.02,SDF=0.302tx>0.15), In=2.00/Out=-1.95, AA=1 |
| UNIT | `U30` | UI_NineSlice_Tween_Colorblind_W2S | **PASS** | 0.01 | 9Slice4x(C=12,Ctr=376)=1, Tween(Mid=45.0,End=50.0)=1, W2S=(960,540)=1, Machado=1 |
| UNIT | `U31` | XPBD_Distance_DihedralBend_TetVolume | **PASS** | 0.01 | Dist(1.8->1.0000==1.0)=1, Bend(z=0.70->-0.00)=1, TetVol(0.1667==0.1667)=1 |
| UNIT | `U32` | Fluid_ShallowWater_And_PBF_Kernels | **PASS** | 0.04 | Poly6(0=147.1>Mid=62.1>Out=0)=1, Spiky(gx=-1819.2<0)=1, SW(h0=0.94,NrmLen=1.000)=1 |
| UNIT | `U33` | Voronoi3D_HalfSpaceClip_VolumeConservation | **PASS** | 0.03 | BoxV=8.0000, DiagHalf=4.0000(Cap=5.657==5.657), Sum=8.0000==8.0 |
| UNIT | `U34` | Vehicle_Pacejka_Ackermann_Suspension | **PASS** | 0.00 | Pacejka(Opt=1.14>Slide=1.09)=1, Ack(In=28.5>Out=22.2,Err=0.00000)=1, Susp(Static=4560N<Comp=10560N)=1 |
| UNIT | `U35` | Char3D_CollideSlide_Slope_SolarElevation | **PASS** | 0.01 | Slide(Err=0.000000)=1, Slope(30W/60B)=1, Sun(06=0.0,12=90.0,18=-0.0,00=-90.0,K=3042<6200)=1 |
| UNIT | `U36` | GAS_Tags_Mitigation_Ballistic_PN | **PASS** | 0.01 | Tags(Hier)=1, Mitig(HS100=100.0,Limb=18.75)=1, Ballistic(Y=30.0,Z=10.0)=1, PN(Ax=70.6>5)=1 |
| UNIT | `U37` | RPG_Inventory_Stacking_Crafting_LootCDF | **PASS** | 0.06 | Stack(25+15=30+11)=1, Eq(Atk=18,Arm=35)=1, Craft=1, LootCDF=1, CycleDet=1 |
| UNIT | `U38` | AdvNav_FlowGradient_SuspicionDecay_SquadTokens | **PASS** | 0.04 | FlowGrad(+X=1.00,+Y=1.00)=1, Susp(0.40->1.00->0.60,LKP=1)=1, Squad(Cap2=2,Re=1,Exp=0)=1 |
| UNIT | `U39` | MeshEditor_FreezeTransform_Origin_DeletePrune | **PASS** | 0.02 | Freeze(Drift=0.00e+00<1e-4,M=I)=1, SetOrigin(dx=4.0,WDrift=0)=1, DelFace(4v->3v)=1, Tan=1 |
| UNIT | `U40` | DQS_180Twist_Volume_WeightBrush_Armature | **PASS** | 0.02 | Twist180(DQS=0.2500m==0.25,LBS=0.0000m,Anti=1)=1, Armature(Extr+Sub+Mir=1,Bones=4)=1 |
| UNIT | `U41` | FCurve_BezierNewton_C1_EulerUnwrap | **PASS** | 0.01 | Newton(MaxErr=1.2e-07<1e-4,C1=0.0010)=1, Euler(175->185->195)=1, Cycles=1 |
| UNIT | `U42` | WorldPartition_CellHash_FloatingOrigin_FP64Precision | **PASS** | 0.01 | Cell=1, Dist=5.00, Raw100km=2.47e-03>1e-3, Rebased=4.43e-07<1e-5(1), Layer=1 |
| UNIT | `U43` | DeltaPatcher_ChaCha20_RFC8439_CRC32_RollingHash | **PASS** | 0.07 | CRC32(0xCBF43926)=1, Roll256=1, RFC8439=1, Auth(Enc=1,Dec=1,BadKey=1,Tamper=1) |
| UNIT | `U44` | SaveGame_Vars_Metadata_AtomicWrite_ZeroTmpLeftover | **PASS** | 9.50 | Write=1, NoTmp=1, Meta(CRC=0xDA3163FE,Map=1,Play=142.5)=1, List=1 |
| UNIT | `U45` | Platform_Monitors_RumbleDecay_BGRA_Swizzle | **PASS** | 0.07 | Monitors=2(1920x1080@240Hz)=1, Motor(65535->32768->0)=1, Swizzle=1 |
| UNIT | `U46` | ViewportRmb_ShortClick_HoldCancel_DragAndReturnCancel | **PASS** | 0.00 | ShortClick=1, Hold350msBlk=1, DragReturnBlk=1 |
| UNIT | `U47` | Typography_ModernFontResolution_WeightSeparation | **PASS** | 0.30 | Reg=SegUIVar.ttf, Semi=seguisb.ttf, Mono=CascadiaMono.ttf, Distinct=1 |
| UNIT | `U48` | VirtualCam_SightlineRaycast_PipDrawerMinimizePullUp | **PASS** | 0.01 | RayHit(6.00m==6.0)=1, PullBar(DownMin=1,UpPop=1)=1, MultiCam=1 |
| UNIT | `U49` | Skinning512_HierarchyAncestorAutoMap_DecoyJntRejected | **PASS** | 0.23 | MaxBones=512, Req=15/15, LU=287(287), RU=288(288), SkinPal=300(300) |
| UNIT | `U50` | BatchAnimImport_ExtensionFilter_FolderScan_DuplicateSkip | **PASS** | 4.50 | Ext=1, Scan=2(2), Pass1(Imp=2,Fail=0), Pass2DupSkip(Imp=0,Skip=2) |
| UNIT | `U51` | SubMeshDetacher_CompactRemap_ClearSkinWeights_ZeroWorldDrift | **PASS** | 0.02 | Verts=4(4), Tris=2(2), SkinCleared=1, PivotErr=7.5e-09, WorldDrift=2.4e-07(<1e-5) |
| UNIT | `U52` | WaterFlowDirection_WindAzimuthPitch_360TurntableVector | **PASS** | 0.01 | WaterDir4Err=8.7e-08(<1e-5), Wind3DLenErr=6.0e-08, ElevZ=0.500 |
| UNIT | `U53` | BehaviorSync_ClayShadeModeMapping_DefaultLitClay | **PASS** | 0.03 | Shaded->LitClay(1)=1, Tex->2=1, Flat->0=1, PreviewSPV(v=7532,f=16068)=1 |
| UNIT | `U54` | PopupLayoutGuard_600FrameZeroDrift_MultiResClamp | **PASS** | 0.01 | Frames=600, HeightDrift=0.0px, ListH=342px, MultiRes3Clamp=1 |
| UNIT | `U55` | CustomLayerManager_CRUD_ColorSoloLock_Matrix_SaveLoad | **PASS** | 1.78 | AddDup=1, Ren=1, SoloRestore=1, Lock=1, MatrixSym=1, SaveLoad=1, Del=1 |
| UNIT | `U56` | LivePiP_CameraBrainLookParity_And_SceneShaderSPIRV | **PASS** | 0.03 | AimDot=1.000000, FovErr=0.0e+00, Preset=2, PreviewSPV(v=7532,f=16068)=1 |
| UNIT | `U57` | CustomShaderLib_All6Templates_SPIRV_And_BadSyntaxReject | **PASS** | 1024.51 | Compiled=6/6, MinSPIRV=17348B, BadSyntaxRejected=1 |
| UNIT | `U58` | UniversalAutoIK_ArbitraryChains_FootPinning_PoseMirror | **PASS** | 0.14 | Arm3(err=0.0000m,len=4.5e-08)=1, Chain5(n=5)=1, FootPins(lf=0.0000,rf=0.0000)=1, Mirror=7 |
| UNIT | `U59` | AntiTunnelCCD_DtInvariantDamping_14BodyCapsules_ZeroClip | **PASS** | 3.92 | CCD35ms(x=-5.09<0,hit=1)=1, XPBDSwept(tun=0)=1, Caps=15(>=14), Pen=0.0000m(<1mm), Swing=21.1deg |
| UNIT | `U60` | FluidHairCloth_BindPoseClearance_CriticallyDamped_IdleVsRun | **PASS** | 4.95 | BindCalm=0.03deg(<2)=1, Idle=2.58deg(<6)=1, Run=18.5deg(8..45)=1, Settle=2.45deg(<2.5)=1 |
| UNIT | `U61` | SoftTissue_ChestAndThigh_AnisotropicEllipsoid_FootstepRecoil | **PASS** | 2.99 | Tags(C=2,T=2)=1, Idle(0.00/0.00mm)=1, Land(C=10.9mm,T=7.3mm)=1, Settle(0.27/0.02)=1, InwardY=-2.82mm(>=-3.1)=1 |
| UNIT | `U62` | EditModelHistory_64Cap_DragCoalescing_BranchClear | **PASS** | 0.89 | Coalesce120->1=1, UndoErr=0.0e+00(<1e-6)=1, BranchClrRedo=1, Cap64=64(1) |
| UNIT | `U63` | SwingTwist_ExactDecomp_AntiTwistElbowWrist_ZeroHyperExt | **PASS** | 0.09 | Decomp(dot=1.00000,tw=40.0,sw=55.0)=1, Elbow(tw=8.0<=10,hyp=0.00==0)=1, Wrist(tw=45.0<=46)=1 |
| FEATURE | `F01` | BinaryAsset_Mmap_Corruption | **PASS** | 16.58 | CMesh=29.8%(mmap=1), BitflipRej=1, CAnim=7.5%(strip=2596) |
| FEATURE | `F02` | VFS_3LayerPriority_Security | **PASS** | 2.67 | Hot20=1, Pak10=1, Disk0=1, TraversalBlocked=1 |
| FEATURE | `F03` | SVGF_1SPP_Denoise_Quality | **PASS** | 2.17 | VarDrop=99.5% (In=0.0678->Out=0.0004), Edge=0.33/0.36, 0NaN=1 |
| FEATURE | `F04` | PrefabSystem_Save_Spawn_Revert | **PASS** | 8.94 | Saved=1, Spawned=10/10, Revert=1 |
| FEATURE | `F05` | SceneSerializer_FullRoundTrip | **PASS** | 6.79 | Saved=1, Loaded=1, Actors=2/2, Match=1 |
| FEATURE | `F06` | EmbeddedShaders_SPIRV_Integrity | **PASS** | 0.29 | ValidSPIRV=28/28 |
| FEATURE | `F07` | RenderGraph_Aliasing_Stress20 | **PASS** | 0.01 | 16-RT FrameGraph: 39.7% VRAM saved (63.0MB -> 38.0MB), Overlaps=0 |
| FEATURE | `F08` | RadianceCascades_ColorBleed_4Casc | **PASS** | 0.00 | MonotonicBilinear=1, FurnaceErr=0.0e+00, Bleed=1.89>0.15, 0NaN=1 |
| FEATURE | `F09` | ReSTIR_SpatialTemporal_MClamp | **PASS** | 4.45 | SafeZero=1, MClamp=21<=21, W=1.62, Bias=0.72%, VarDrop=74.2% |
| FEATURE | `F10` | PathTracer_CornellBox_SAHBVH | **PASS** | 0.86 | 16-SPP SAH-BVH Cornell: RedBleed=0.204, GreenBleed=0.089, Furnace=1.000, 0NaN=1 |
| FEATURE | `F11` | SVO_64Cube_SDFGI_DFAO | **PASS** | 8.50 | 64^3 SVO=35833 (88.7% sparse), SdfErr=0.000<=0.25, DFAO(Corner=0.13/Open=1.00), RedGI=0.78 |
| FEATURE | `F12` | WFC_Dungeon16x16_Topology_Mesh | **PASS** | 9.08 | 3x 16x16 Presets: Contra=0, Edges=480/100%, MaxSolve=0.35ms(<20ms), Walk=251, Tris=17760, BadMesh=0 |
| FEATURE | `F13` | MarchingCubes_32Cube_Sphere_Cave_Mesh | **PASS** | 14.14 | Sphere32^3(RadErr=0.0076m<=0.05,Wind=0.9995), 3xCave(Tris=10916,Max=4.8ms), Bad=0 |
| FEATURE | `F14` | Terrain_WarpedCanyon_Thermal_Foliage | **PASS** | 5.48 | Canyon65^2(dH=15.8m,Slope=6.43->1.16,Mono=1), BridsonFoliage(N=64,Viol=0) |
| FEATURE | `F15` | TreeGenerator_SpaceCol120_LSystem_Mesh | **PASS** | 0.37 | SpaceCol120(Br=87>30,r=0.21->0.032,Mono=1,Tris=1438), LSys(Br=74,Tris=1832), Bad=0 |
| FEATURE | `F16` | Tilemap2D_AutoTile_Grid_Mesh_RoundTrip | **PASS** | 0.03 | AutoTile(Int=46==46,Iso=0==0,Inner=45!=46), 3ModesMesh(HexTris=276,Bad=0) |
| FEATURE | `F17` | Physics2D_Platformer_Coyote_OneWay_Slope | **PASS** | 0.03 | Coyote(80ms=1,150msBlk=1), OneWay(Up=2.96m>2.2,Land=1), VarJumpCut=1 |
| FEATURE | `F18` | Lighting2D_4Wall_Shadows_FogOfWar_Perf | **PASS** | 0.06 | 4WallVis(Front=1,Behind=0,Gap=1,V=60,Time=0.013ms), FoW(Vis=1,Mem=1) |
| FEATURE | `F19` | Camera2D_Hitstop60ms_SceneParallax | **PASS** | 0.02 | ParallaxScene(Sky=10.0,Mtn=7.5,FG=0.0), Hitstop60ms(Frozen=3/3,TotalFrz=60ms,Rec=0.016s) |
| FEATURE | `F20` | Localization_CSV_JSON_Plural_HotSwap | **PASS** | 0.10 | CSV=1, JSON=1, EN(Pl='1 apple'/'5 apples')=1, ID(Save='Simpan Progres',Pl='5 apel')=1, Fallback=1 |
| FEATURE | `F21` | UI_LayoutGroup_HBox_VBox_Grid_FocusNav | **PASS** | 0.00 | 6Kids(HBox=1,VBox=1,Grid3x2=1,0-Overlap), FocusCycle(0->1->4->3->0)=1 |
| FEATURE | `F22` | XPBD_Cloth16x16_SphereDrape_SoftBodyVol_Perf | **PASS** | 18.56 | Cloth16x16(Stretch=1.0259,Avg=0.287ms,Drape=1.00/0.27,Imp=6626), Soft(Vol=1.0000,Tets=40), Rope=1 |
| FEATURE | `F23` | Fluid_ShallowWater64_PBF1024_Stability | **PASS** | 308.09 | SW64(E=11.43->0.41,NaN=0), PBF1024(Rho=0.963[0.85..1.15],Step=11.69ms,NaN=0), Lazy=1 |
| FEATURE | `F24` | Voronoi16_Cube8m3_StructuralBFS_DebrisPool | **PASS** | 0.51 | Vor16(Vol=8.0000m3/8.0,Bonds=52,Time=0.42ms), BFS(Del1->0,Del2->2), Pool=1 |
| FEATURE | `F25` | Vehicle3D_120Steps_Acceleration_Suspension_Drift | **PASS** | 0.11 | Run120(V=13.7m/s>10,Y=12.3m,MinZ=0.86m,Gnd=4/4), DriftTurn(X=1.86m,Z=1.05m,NaN=0) |
| FEATURE | `F26` | Char3D_StepUp_SteepSlope_MovingPlatform_Vault | **PASS** | 0.04 | Step0.35(Z=0.35m)=1, Steep60(Z=0.00m)=1, MovPlat(X=1.97m)=1, Vault1m(Z=1.00m)=1 |
| FEATURE | `F27` | GAS_Fireball_Cooldown_Stun_Headshot_Homing | **PASS** | 0.03 | GAS(MP 100->80->60,CD=1,StunExp=1)=1, Headshot(HS=50.0,Sw=60.0)=1, Homing(Hit=1,VHP=70.0)=1 |
| FEATURE | `F28` | RPG_Loot10k_Dialogue3Choice_QuestDAG_JSON | **PASS** | 0.28 | Loot10k(MaxErr=0.54%<=2%)=1, DlgGate=1, QuestDAG(Valid=1,Q1Done=1,Q2Act=1,HUD=1)=1, JSON=1 |
| FEATURE | `F29` | AdvNav_JPS64_Funnel_FlowField1k_Octree3D | **PASS** | 2.91 | JPS64(Len=146.95==146.95,Spd=11.9x>=4x,Nodes=11/2006,Fun=7<126)=1, FF1k(0.019ms<1.5)=1, Oct3D(Wps=2,N=1353)=1 |
| FEATURE | `F30` | MeshEditor_Solidify_Mirror_Array_Subdiv_Separate | **PASS** | 0.09 | Stack(2->12->24->120,NaN=0,Deg=0)=1, Subdiv(8/32)=1, Merge24->Sep(2 parts:12+12)=1 |
| FEATURE | `F31` | GVB64_CloseThighs_ZeroBleed_WeightBrush | **PASS** | 15.80 | GVB64(Bleed=0.00168<0.01,Self=1.00,SumErr=1.2e-07,15.4ms)=1, Brush(Add=78,Blur=78,Err=1.2e-07)=1 |
| FEATURE | `F32` | NLA_PoseMirror_OnionSkin_IKBake_RootMotion | **PASS** | 0.10 | NLA(1.0->5.0->9.0)=1, Mir=1, Onion=4, IKBake(MaxErr=0.00019m<0.002)=1, RootMot(dY=3.0)=1 |
| FEATURE | `F33` | WorldPartition_20km_200Actors_Stream250m_Rebase15km | **PASS** | 0.09 | Cells(6/196,InR=1,Out=1), Actors(8/200), Rebase=2, MaxErr=6.39e-06<1e-5(1), Unload=1 |
| FEATURE | `F34` | DeltaPatch1MB_5PctEdit_CPakChaCha20Encrypt_TamperReject | **PASS** | 47.25 | Delta1MB(4.92%<15%,Exact=1,BadRej=1), CPakEnc(Save=1,Dec=1,WrongKeyRej=1,TamperRej=1) |
| FEATURE | `F35` | SaveGame_3Actors_TransformRestore_1ByteCorruptReject_AutoSave | **PASS** | 17.55 | Save=1, AutoSave=1, Restore(MaxErr=0.0e+00<1e-4,Vars=1,GAS=1)=1, Corrupt1BRej=1 |
| FEATURE | `F36` | Platform_PNGScreenshot_HeaderVerify_XInputRumbleSafe | **PASS** | 9.39 | PNG(64x48,12404B>1KB,Hdr=1)=1, RumbleSafe(52428->26214->0)=1 |
| FEATURE | `F37` | ViewportRmb_CameraLookFly_OverlayGizmoSuppression | **PASS** | 0.00 | FlyBlk=1, OverlayBlk=1, GizmoBlk=1, OrbitBlk=1, FollowupClick=1 |
| FEATURE | `F38` | Typography_TrueTypeSFNTHeaders_All4WeightsValid | **PASS** | 0.43 | SFNT_TTF(Reg=1,Semi=1,Bold=1,Mono=1) |
| FEATURE | `F39` | VirtualCam_MultiCamSelector_PullUpIncremental_SightlineNearest | **PASS** | 0.01 | MultiCam(Init=0,Sel3=2), IncDragUp=1, ClickPop=1, NearestHit(Idx=1,4.0m)=1 |
| FEATURE | `F40` | RealFBX_RappaVsHanya_RetargetParity_7MixamoAnims | **PASS** | 110.58 | RealFBX(Hanya=233,Rappa=294,LU=Shoulder_L[287],RU=Shoulder_R[288]), Anims=7/7, WorstLimbDiff=3.24deg(<12), NaN=0 |
| FEATURE | `F41` | BatchAnimImport_7RealMixamoFBX_SmartStemNaming | **PASS** | 80.73 | RealMixamo7(Imp=7/7,Fail=0,MinTracks=58,CleanStem=1,ReImportSkip=7/7) |
| FEATURE | `F42` | SubMeshDetacher_RealFBX_RappaWeaponDetach_StandaloneActor | **PASS** | 42.79 | RappaPart='Rappa_00_Mat_Hair'(SubMeshes=8,DetVerts=13521/116427,Tris=4507,ZeroSkin=1,PivErr=3.0e-08,NaN=0) |
| FEATURE | `F43` | PhysicsLab_CharacterBonePhysics_WindAzimuthReversal_Response | **PASS** | 2.91 | Wind+X(dx=0.066m,defl=24.0deg), Wind-X(dx=-0.066m,defl=24.0deg), Reversed=1 |
| FEATURE | `F44` | BehaviorSync_LitClay_NeutralGrey_3PointStudioLighting | **PASS** | 0.01 | ClayFront=0.82, Side=0.69, Back=0.73, ChromaDiff=0.006(<0.08)=1 |
| FEATURE | `F45` | AddComponentDrawer_NoShrink_TopEdgeFlip_MinVisibleRows | **PASS** | 0.00 | BottomAbove(ListH=342px,Rows=15)=1, TopFlip=1, HD720(ListH=342px)=1 |
| FEATURE | `F46` | CustomLayers_SceneCulling_SafeDeleteFallback_JoltMatrix | **PASS** | 5.17 | Custom(L8,L9), SoloVis=1/3, Restored=3/3, JoltMatrixSync=1, DelFallback=1 |
| FEATURE | `F47` | LivePiP_SceneParity_CSMShadowProj_LayerMask_SkinSlots | **PASS** | 0.02 | WorldXform=1, LayerFilter(Def=1,Hid=1)=1, SkyParity=1 |
| FEATURE | `F48` | CustomShaderCreator_DiskCRUD_And_RTMultiBouncePersistence | **PASS** | 14.71 | LibCRUD=1, DiskReload=1, Del=1, Bounces(4/8/3)=1, RTReflSPV(53976B)=1 |
| FEATURE | `F49` | BlenderActionAuthoring_DistinctMultiClips_AutoIKKeyframes | **PASS** | 0.25 | WaveUpZ=1.10m, ReachDownZ=0.69m, Delta=0.41m(>0.25)=1, Keys=2, RemKey=1 |
| FEATURE | `F50` | RealFBX_Rappa_AlwaysLiveScarfHairPhysics_FastRun_HipHop | **PASS** | 379.53 | RealRappa(Bones=294,Caps=16,Hair=68,Cloth=67), ScarfSwing=99.8deg(>12), HairSwing=114.0deg(>8), Clip=0.0010m(<1mm), NaN=0 |
| FEATURE | `F51` | RealFBX_Rappa_IdleCalm_Vs_FastRunFluid_ZeroSideEjection | **PASS** | 314.13 | RealRappa Idle(avg=3.94<6,p95=11.0<16,dF=0.16)=1, Run(avg=24.90,pk=67.9<90,ratio=6.3x)=1 |
| FEATURE | `F52` | RealFBX_Rappa_ChestAndThigh_SoftTissue_FastRun_ZeroRibClip | **PASS** | 290.60 | RealRappa(C=4,T=2) Idle(0.66/0.24mm)=1, Run(C=9.9mm,T=7.4mm)=1, InY=-1.59mm(>=-3.1)=1, NaN=0 |
| FEATURE | `F53` | EditModel_10MixedOps_10xUndo_10xRedo_ExactPoseKeysSubMesh | **PASS** | 0.39 | Ops10=1, Undo10(Err=0.0e+00<1e-6,Keys=0,Part2=Vis)=1, Redo10(Clips=2,Keys=2,Part2=Rem)=1 |
| FEATURE | `F54` | FullBodyReachCascade_OverReach65cm_ClavicleSpineHips_PinnedFeet | **PASS** | 0.06 | Clav=12.7deg(>6), Spine=21.5deg(>8), Hips=0.18m, Elbow(tw=0.0,hyp=0.0), LenErr=1.8e-07, FeetErr=(0.0000,0.0000) |

