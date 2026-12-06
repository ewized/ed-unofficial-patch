#pragma once

// Physical -Z runtime poses composed independently before conversion to the
// game's +Z scene rows. The measured eye delta follows native_temporal's
// head*eye endpoint convention, including canted opposite-eye selections.
void fgComposePose(const float a[12], const float b[12], float out[12]) {
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            out[r * 4 + c] = 0;
            for (int k = 0; k < 3; ++k) out[r * 4 + c] += a[r * 4 + k] * b[k * 4 + c];
        }
        out[r * 4 + 3] = a[r * 4 + 3];
        for (int k = 0; k < 3; ++k) out[r * 4 + 3] += a[r * 4 + k] * b[k * 4 + 3];
    }
}
void fgGamePose(const float runtime[12], float game[12]) {
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c)
        game[r * 4 + c] = ((r == 2) != (c == 2)) ? -runtime[r * 4 + c] : runtime[r * 4 + c];
}
void fgHeadContinuityTests() {
    using namespace edvr;
    for (float cant : {0.f, 15.f}) for (bool pitch : {false, true})
        for (float turn : {-.5f, .5f, -4.f, 4.f, -12.f, 12.f}) {
            float head[2][12], eyes[2][12], runtime[2][2][12], game[2][2][12];
            rows34(0, 0, 0, 0, head[0]);
            rows34(pitch ? 0 : turn, .01f, -.02f, .03f, head[1]);
            if (pitch) {
                const float radians = turn * .017453292519943f;
                head[1][5] = head[1][10] = cosf(radians);
                head[1][6] = -sinf(radians); head[1][9] = sinf(radians);
            }
            rows34(-cant, -.032f, 0, 0, eyes[0]); rows34(cant, .032f, 0, 0, eyes[1]);
            for (int f = 0; f < 2; ++f) for (int eye = 0; eye < 2; ++eye) {
                fgComposePose(head[f], eyes[eye], runtime[f][eye]);
                fgGamePose(runtime[f][eye], game[f][eye]);
            }
            for (int source = 0; source < 2; ++source) for (int target = 0; target < 2; ++target) {
                float measured[9], residual = -1, difference[9]{};
                temporalHeadDelta(runtime[0][target], runtime[1][target], measured);
                check(temporalCameraHeadResidual(game[0][source], game[1][source], source, source,
                          target, eyes, eyes, measured, residual, difference) && residual < .001f,
                      "matching physical head motion has zero same-eye camera residual, including fast canted turns");
                checkNear(temporalRotationAngleDeg(difference), residual, .001f,
                          "camera residual diagnostics use the same mapped rotation as admission");
                TemporalCameraGate gate; gate.refOwn = true;
                float W[9], tv[3], moved[3];
                temporalWorldFromRows(game[0][source], game[1][source], W, tv, moved);
                const auto verdict = temporalCameraGateStep(gate, game[0][source], game[1][source],
                                                            .04, residual, W, tv);
                check(verdict.verdict == TemporalCameraVerdict::Own && !verdict.carried,
                      "large matching head turns pass the unchanged three-degree ownership gate");
                // A parked/stale camera must not be accepted merely because
                // its own frame delta is zero during a fast head turn.
                if (fabsf(turn) > 3) {
                    residual = -1;
                    check(temporalCameraHeadResidual(game[0][source], game[0][source], source, source,
                              target, eyes, eyes, measured, residual) && residual > 3,
                          "stale camera remains outside the unchanged residual limit during a head shake");
                }
            }
        }

    float eyes[2][12], previous[12], current[12], measured[9], difference[9];
    rows34(-15, -.032f, 0, 0, eyes[0]); rows34(15, .032f, 0, 0, eyes[1]);
    rows34(0, 0, 0, 0, previous); rows34(0, 0, 0, 0, current);
    temporalHeadDelta(previous, current, measured);
    for (int fault = 0; fault < 6; ++fault) {
        float badEyes[2][12], badCurrent[12], badDelta[9];
        memcpy(badEyes, eyes, sizeof(eyes)); memcpy(badCurrent, current, sizeof(current));
        memcpy(badDelta, measured, sizeof(measured));
        if (fault == 2) badEyes[0][0] = 0;
        if (fault == 3) badCurrent[7] = std::numeric_limits<float>::quiet_NaN();
        if (fault == 4) badDelta[0] = 0;
        float residual = 123;
        std::fill(difference, difference + 9, 456.f);
        check(!temporalCameraHeadResidual(previous, badCurrent, fault == 0 ? -1 : 0,
                  fault == 1 ? 1 : 0, 0, eyes, badEyes, fault == 5 ? nullptr : badDelta,
                  residual, difference) && residual == 123 && difference[0] == 456,
              "missing, invalid or ambiguous camera/head provenance cannot replace residual outputs");
    }
}
