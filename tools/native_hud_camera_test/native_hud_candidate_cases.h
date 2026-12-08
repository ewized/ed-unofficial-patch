#pragma once
// Included inside native_hud_camera_test, after its analytic world samples.
// Candidate matrices are built from lens and camera axes, independently of
// the production projection decoder.
using CandidatePredicate=bool (*)(const native_hud_projection::Scene&,const openxr::RawFov&);
inline native_hud_projection::Scene candidateScene(const Sample& camera,const openxr::RawFov& lens){
    native_hud_projection::Scene scene;
    std::memcpy(scene.view,camera.rows,sizeof(scene.view));
    const double sx=2./(lens.right-lens.left),sy=2./(lens.bottom-lens.top);
    const double cx=-(lens.right+lens.left)/(lens.right-lens.left);
    const double cy=-(lens.bottom+lens.top)/(lens.bottom-lens.top);
    for(unsigned row=0;row<3;++row){
        scene.clip[row*4]=float(sx*camera.rows[row*4]+cx*camera.rows[row*4+2]);
        scene.clip[row*4+1]=float(sy*camera.rows[row*4+1]+cy*camera.rows[row*4+2]);
        scene.clip[row*4+2]=0;
        scene.clip[row*4+3]=camera.rows[row*4+2];
    }
    scene.clip[14]=.025f;return scene;
}
inline bool oldFiniteRowsCandidate(const native_hud_projection::Scene& scene,const openxr::RawFov&){
    return finiteRows(scene.view);
}
inline bool currentWorldCandidate(const native_hud_projection::Scene& scene,const openxr::RawFov& lens){
    return captureProjection(scene,lens)==CandidateRefusal::None;
}
inline void candidateProjectionCases(CandidatePredicate accepts){
    for(unsigned multiplier:{2u,3u})for(unsigned eye=0;eye<2;++eye){
        const auto source=makeSource(multiplier);
        const auto& raw=source.temporalCurrent.frusta[eye];
        const openxr::RawFov expected{raw[0],raw[1],raw[2],raw[3]};
        const auto camera=worldSample(source.current,eye,turn(.43,-.21),{9,-3,12});
        const auto original=candidateScene(camera,expected);
        check(accepts(original,expected),"world candidate: matching asymmetric lens and camera axes accepted");
        auto bad=original;for(unsigned row=0;row<3;++row)bad.clip[row*4]*=1.25f;
        check(!accepts(bad,expected),"world candidate: finite camera with wrong FOV refused");
        bad=original;for(unsigned row=0;row<3;++row)bad.clip[row*4]+=.15f*bad.clip[row*4+3];
        check(!accepts(bad,expected),"world candidate: finite camera with wrong off-axis projection refused");
        bad=original;bad.clip[14]=-.025f;
        check(!accepts(bad,expected),"world candidate: finite camera with invalid depth law refused");
        bad=original;for(unsigned row=0;row<3;++row)bad.clip[row*4+3]=0;bad.clip[15]=1;
        check(!accepts(bad,expected),"world candidate: screen-space constant W refused");
        bad=original;bad.clip[0]=std::numeric_limits<float>::quiet_NaN();
        check(!accepts(bad,expected),"world candidate: nonfinite projection refused despite finite view");
        auto wrongCamera=worldSample(source.current,eye,turn(.73,-.21),{9,-3,12});
        const auto sameLens=candidateScene(wrongCamera,expected);
        check(accepts(sameLens,expected),"world candidate: matching lens alone does not claim camera identity");
        Pair actual{worldSample(source.previous,eye,turn(.43,-.21),{9,-3,12}),camera};
        XrPosef sentinel{};sentinel.orientation.w=.5f;sentinel.position={11,12,13};auto output=sentinel;
        check(qualify(actual,sameLens.view,source,eye,output)==Refusal::BoundCamera && unchanged(output,sentinel),
            "world candidate: same-lens wrong camera remains refused downstream");
    }
}
inline void candidateOwnerCases(){
    candidateProjectionCases(&currentWorldCandidate);
    const auto source=makeSource(3);const auto camera=worldSample(source.current,0,turn(.43,-.21),{9,-3,12});
    const auto& raw=source.temporalCurrent.frusta[0];const float shift[]={.013f,-.021f};
    const openxr::RawFov unshifted{raw[0],raw[1],raw[2],raw[3]};
    const openxr::RawFov shifted{raw[0]+shift[0],raw[1]+shift[0],raw[2]+shift[1],raw[3]+shift[1]};
    const auto scene=candidateScene(camera,shifted);
    check(captureProjection(scene,shifted)==CandidateRefusal::None,"world candidate: current tangent shift qualifies the actual jittered lens");
    check(captureProjection(scene,unshifted)==CandidateRefusal::FieldOfView,"world candidate: same projection with stale jitter refused");
    auto invalid=shifted;invalid.left=invalid.right;
    check(captureProjection(scene,invalid)==CandidateRefusal::FieldOfView,"world candidate: unusable advertised lens refused");
    Sample selected;selected.sceneFrame=81;selected.sequence=121;
    check(needsCapture(selected,81,121),"world candidate: rejected first sample leaves current-frame search open");
    selected.valid=true;
    check(!needsCapture(selected,81,121),"world candidate: first qualified sample closes current-frame search");
    check(needsCapture(selected,82,121) && needsCapture(selected,81,122),"world candidate: previous frame or sequence never closes current search");
}
