# optical-lens (experimental, standalone)
Prerecorded video seen through up to 4 floating refractive glass lenses (circle + horizontal capsule). Not a production scene; not registered with SceneManager; no HUD/runtime contract touched.
Build/run: `cd sketches/optical-lens && make Release -j4 && bin/optical-lens.app/Contents/MacOS/optical-lens`
Media: `bin/data/media/` if populated, else `assets/shared/media/` (SharedMediaRoot.h). No camera.
Code: reusable `shared/src/optical-lens/{OpticalLens,OpticalLensRenderer,OpticalLensShaders}.h` (header-only, GLSL 1.20, one full-frame pass, no FBOs/readbacks); scene-local `src/LensDirector.h` (3 compositions: Portrait Capsule, Specimen Lens, Drift Field).
Keys: N next composition, 1/2/3 direct, R reseed, F freeze, A auto-cycle, G gui, D debug (mask/normal/owner), B base-video-only, O rotate lens0 90deg, L lenses on/off, [ ] video, S screenshot.
Env: OL_VIDEO=<substr> OL_COMP=0..2 OL_SEED=n OL_SIZE=WxH OL_FIXED_DT OL_PAUSE=<0..1 video pos> OL_SHOT=<png> (captures + exits) OL_PERF=<frames> OL_NOVSYNC OL_BASE OL_EMPTY OL_REFR OL_TINT OL_DEBUG OL_NOGUI OL_NOCYCLE.
Coordinates: lens center normalized (0,0 top-left); radius/halfLength in canvas-height units; effect strengths in px @720p scaled by H/720.
Overlap: per pixel the strongest coverage*presence lens wins (ties -> lower index); only the winner is shaded.
Pi/GLES2: UNTESTED (fwidth needs OES_standard_derivatives; 4-lens loop with break).
