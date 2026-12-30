/* Saloon model built in code for this project (three.js r160, global THREE).
   Metres. s runs nose (0) to tail (4.92); the car is centred on x, nose towards -x.
   The body is one lofted surface. Windows, lamps, grille and shut lines are masks projected on to it. */
const LEN = 4.92, AXLES = [0.915, 3.827], WHEEL_Y = 0.343;

// Smooth curve through [x, y] points without overshoot (monotone cubic).
function curve(p) {
  const n = p.length, d = [], m = [];
  for (let i = 0; i < n - 1; i++) d.push((p[i + 1][1] - p[i][1]) / (p[i + 1][0] - p[i][0]));
  for (let i = 0; i < n; i++) m.push(i === 0 ? d[0] : i === n - 1 ? d[n - 2] : d[i - 1] * d[i] <= 0 ? 0 : 2 * d[i - 1] * d[i] / (d[i - 1] + d[i]));
  return x => {
    if (x <= p[0][0]) return p[0][1];
    if (x >= p[n - 1][0]) return p[n - 1][1];
    let i = 0; while (x > p[i + 1][0]) i++;
    const h = p[i + 1][0] - p[i][0], t = (x - p[i][0]) / h, t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * p[i][1] + (t3 - 2 * t2 + t) * h * m[i] + (3 * t2 - 2 * t3) * p[i + 1][1] + (t3 - t2) * h * m[i + 1];
  };
}
const top_ = curve([[0, .66], [.03, .725], [.1, .79], [.48, .9], [.9, .975], [1.38, 1.025], [1.62, 1.14], [1.95, 1.31], [2.25, 1.41], [2.75, 1.455], [3.2, 1.435], [3.6, 1.35], [3.95, 1.215], [4.2, 1.115], [4.45, 1.075], [4.78, 1.045], [4.88, .98], [4.92, .9]]);
const belt = curve([[0, .62], [.1, .725], [.48, .845], [.9, .925], [1.5, .985], [2.6, 1.005], [3.7, 1.03], [4.3, 1.025], [4.78, .985], [4.92, .86]]);
const crease = curve([[0, .56], [.1, .64], [.5, .765], [1, .83], [2.5, .865], [4, .905], [4.7, .9], [4.92, .8]]);
const sill = curve([[0, .3], [.1, .2], [.5, .17], [4.3, .19], [4.75, .26], [4.92, .4]]);
const wide = curve([[0, .5], [.03, .63], [.09, .74], [.2, .825], [.45, .895], [.9, .93], [2.4, .937], [3.8, .932], [4.3, .905], [4.62, .855], [4.8, .78], [4.89, .67], [4.92, .56]]);

function section(s) {
  const W = wide(s), b = belt(s), c = crease(s), k = sill(s), out = [];
  const inset = .03 + .035 * Math.min(1, s / .8) * Math.min(1, (LEN - s) / .5);
  // Flank: tucked sill, flat door skin with a slight hollow, a sharp shoulder crease, then in to the belt line.
  const flank = curve([[0, W - .1], [.1, W - .045], [.22, W - .012], [.34, W - .004], [.62, W - .024], [.86, W - .02], [.95, W], [1, W - .004]]);
  for (let i = 0; i <= 8; i++) out.push([k, (W - .1) * i / 8]);
  for (let i = 1; i <= 34; i++) { const t = i / 34; out.push([k + (c - k) * t, flank(t)]); }
  for (let i = 1; i <= 8; i++) { const t = i / 8; out.push([c + (b - c) * t, W - .004 - (inset - .004) * Math.pow(t, 1.5)]); }
  // Bonnet, cabin and boot in one: a superellipse whose height follows the centre line.
  const Wb = W - inset, side = Math.tanh((2.75 - s) * 2.2);
  for (let i = 1; i <= 46; i++) {
    const a = i / 46 * Math.PI / 2, co = Math.max(0, Math.cos(a)), si = Math.sin(a);
    const crown = Math.max(.004, top_(Math.min(LEN, Math.max(0, s - side * .3 * co * co * Math.min(1, s / 1.2, (LEN - s) / .7)))) - b);
    const n = 2.35 + .45 * Math.max(0, 1 - crown / .3);
    out.push([b + crown * Math.pow(si, 2 / n), Wb * Math.pow(co, 2 / n)]);
  }
  return out;
}

function bodyGeometry() {
  const N = 260, pos = [], idx = [];
  let row = 0;
  for (let i = 0; i <= N; i++) {
    const s = LEN * (.5 - .5 * Math.cos(Math.PI * i / N)), half = section(s);
    const loop = half.concat(half.slice(1, -1).reverse().map(([y, z]) => [y, -z]));
    row = loop.length;
    for (const [y, z] of loop) pos.push(s - LEN / 2, y, z);
  }
  for (let i = 0; i < N; i++) for (let j = 0; j < row; j++) {
    const a = i * row + j, b = i * row + (j + 1) % row, c = a + row, d = b + row;
    idx.push(a, c, b, b, c, d);
  }
  for (const end of [0, N]) {                       // close nose and tail
    const o = pos.length / 3, half = section(end ? LEN : 0), mid = (half[0][0] + half[half.length - 1][0]) / 2;
    pos.push((end ? LEN : 0) - LEN / 2, mid, 0);
    for (let j = 0; j < row; j++) { const a = end * row + j, b = end * row + (j + 1) % row; end ? idx.push(a, o, b) : idx.push(a, b, o); }
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  g.setIndex(idx); g.computeVertexNormals();
  return g;
}

/* ---- masks. Drawn in metres; channels: R glass, G black trim, B bright metal. Lamps: R red, G white ---- */
const RED = '#f00', GRN = '#0f0', BLU = '#00f';
function mask(w, h, px, paint) {
  const c = document.createElement('canvas'); c.width = w * px; c.height = h * px;
  const g = c.getContext('2d'); g.fillStyle = '#000'; g.fillRect(0, 0, c.width, c.height);
  g.setTransform(px, 0, 0, -px, 0, h * px); g.lineJoin = g.lineCap = 'round';
  paint(g);
  const t = new THREE.CanvasTexture(c); t.anisotropy = 8;
  return t;
}
const poly = (g, p, fill, stroke, w) => {
  g.beginPath(); p.forEach(([x, y], i) => i ? g.lineTo(x, y) : g.moveTo(x, y)); g.closePath();
  if (stroke) { g.strokeStyle = stroke; g.lineWidth = w; g.stroke(); }
  if (fill) { g.fillStyle = fill; g.fill(); }
};
const wire = (g, d, col, w) => { g.strokeStyle = col; g.lineWidth = w; g.stroke(new Path2D(d)); };
const shape = (g, d, col) => { g.fillStyle = col; g.fill(new Path2D(d)); };

const SIDE_GLASS = 'M1.6 1.03C1.78 1.13 1.95 1.24 2.12 1.302C2.3 1.352 2.6 1.366 2.85 1.366C3.15 1.366 3.4 1.33 3.62 1.268C3.82 1.21 4.0 1.13 4.1 1.074Q4.1 1.058 4.04 1.057Q2.8 1.03 1.6 1.03Z';
const HEAD_SIDE = 'M0 .6C.2 .63 .4 .675 .6 .775Q.6 .8 .55 .797C.35 .775 .15 .74 0 .7Z';
const HEAD_FRONT = 'M.43 .635L.6 .612L1 .63V.79L.7 .755L.44 .695Z';
const MASKS = () => ({
  side: mask(LEN, 1.5, 416, g => {
    wire(g, SIDE_GLASS, BLU, .034); shape(g, SIDE_GLASS, GRN);
    g.save(); g.clip(new Path2D(SIDE_GLASS));
    poly(g, [[1.72, 1.0], [1.72, 1.4], [2.69, 1.4], [2.735, 1.0]], RED); poly(g, [[2.83, 1.0], [2.8, 1.4], [3.55, 1.4], [3.72, 1.0]], RED); poly(g, [[3.77, 1.0], [3.62, 1.4], [4.3, 1.4], [4.3, 1.0]], RED);
    wire(g, SIDE_GLASS, GRN, .02); g.restore();
    // shut lines
    for (const d of ['M1.45 .25C1.4 .5 1.42 .8 1.52 1.0', 'M2.77 .25V1.03', 'M3.47 .3C3.52 .5 3.6 .62 3.74 .75Q3.8 .9 3.78 1.03', 'M1.45 .25H3.44', 'M.62 .785C.9 .9 1.2 .95 1.5 .985', 'M.62 .77Q.55 .6 .56 .5', 'M4.42 .87Q4.36 .7 4.37 .52']) wire(g, d, GRN, .008);
    shape(g, 'M1.2 .15H3.55V.235H1.2Z', GRN);
    for (const x of [2.5, 3.5]) { wire(g, `M${x - .1} .872L${x + .1} .876`, GRN, .05); wire(g, `M${x - .095} .88L${x + .095} .884`, BLU, .024); }
    shape(g, HEAD_SIDE, GRN);
    for (const x of AXLES) { g.beginPath(); g.arc(x, WHEEL_Y, .378, 0, 7); g.strokeStyle = GRN; g.lineWidth = .016; g.stroke(); }
    shape(g, 'M0 .26L.3 .3Q.34 .42 .28 .43L0 .42Z', GRN);
  }),
  sideLamp: mask(LEN, 1.5, 416, g => {
    wire(g, 'M.02 .625C.2 .648 .38 .69 .53 .757', GRN, .02);
    shape(g, 'M4.44 .9L5 .84V.955L4.5 .985Q4.42 .975 4.44 .9Z', '#500'); wire(g, 'M5 .862L4.475 .913Q4.455 .965 4.51 .968L5 .938', RED, .014);
  }),
  front: mask(1, 1, 768, g => {
    shape(g, HEAD_FRONT, GRN);
    poly(g, [[0, .715], [.33, .715], [.385, .66], [.33, .33], [0, .33]], GRN, BLU, .035);
    for (let y = .37; y < .7; y += .052) { g.fillStyle = BLU; g.fillRect(0, y, .335 + (y - .33) * .13, .009); }
    poly(g, [[.45, .42], [.86, .46], [.86, .3], [.47, .28]], GRN); wire(g, 'M.5 .345L.84 .37', BLU, .01);
    g.fillStyle = GRN; g.fillRect(0, .2, 1, .035);
  }),
  frontLamp: mask(1, 1, 768, g => { wire(g, 'M.47 .655L.62 .634L1 .65', GRN, .02); wire(g, 'M.47 .657L.485 .69', GRN, .016); for (const z of [.56, .68]) { g.beginPath(); g.arc(z, .69, .022, 0, 7); g.fillStyle = '#070'; g.fill(); } }),
  rear: mask(1, 1, 768, g => {
    wire(g, 'M0 .795H.36', BLU, .012); wire(g, 'M.42 1.0V.79Q.42 .7 .34 .69H0', GRN, .008); g.fillStyle = GRN; g.fillRect(0, .2, .72, .16);
    g.fillStyle = BLU; g.fillRect(.44, .33, .2, .05); g.fillStyle = GRN; g.fillRect(.455, .34, .17, .03);
  }),
  rearLamp: mask(1, 1, 768, g => { shape(g, 'M.4 .83H1V.96L.44 .945Z', '#500'); wire(g, 'M.44 .855H1M.45 .925L1 .935', RED, .02); }),
  top: mask(LEN, 1, 300, g => {
    // windscreen and rear screen, black surround
    shape(g, 'M1.36 -.1C1.38 .3 1.45 .58 1.66 .76L2.24 .56Q2.17 .3 2.16 -.1Z', GRN); shape(g, 'M1.41 -.1C1.43 .3 1.5 .55 1.68 .71L2.2 .53Q2.13 .3 2.12 -.1Z', RED);
    shape(g, 'M4.24 -.1C4.23 .3 4.18 .52 4.03 .7L3.5 .56Q3.56 .3 3.57 -.1Z', GRN); shape(g, 'M4.2 -.1C4.19 .3 4.13 .5 4.01 .655L3.54 .53Q3.6 .3 3.61 -.1Z', RED);
    wire(g, 'M.17 0C.18 .35 .25 .5 .5 .7C.8 .8 1.2 .81 1.5 .8', GRN, .009); wire(g, 'M4.28 0C4.27 .4 4.22 .62 4.2 .7L4.8 .66', GRN, .009);
    wire(g, 'M2.3 .56C2.6 .59 3.2 .59 3.45 .56', GRN, .012);
  }),
});

function bodyMaterial(paint) {
  const m = new THREE.MeshPhysicalMaterial({color: paint, metalness: .55, roughness: .34, clearcoat: 1, clearcoatRoughness: .04, side: THREE.DoubleSide});
  const u = Object.fromEntries(Object.entries(MASKS()).map(([k, v]) => ['m_' + k, {value: v}]));
  u.lampOn = {value: 1};
  m.userData.u = u;
  m.onBeforeCompile = sh => {
    Object.assign(sh.uniforms, u);
    sh.vertexShader = sh.vertexShader.replace('#include <common>', '#include <common>\nvarying vec3 oP;varying vec3 oN;')
      .replace('#include <begin_vertex>', '#include <begin_vertex>\noP=position;oN=normal;');
    sh.fragmentShader = sh.fragmentShader.replace('#include <common>', `#include <common>
      varying vec3 oP;varying vec3 oN;uniform float lampOn;
      uniform sampler2D ${Object.keys(u).filter(k => k !== 'lampOn').join(',')};
      vec3 mk;vec3 lp;`)
      .replace('#include <color_fragment>', `#include <color_fragment>
      { float s=oP.x+${(LEN / 2).toFixed(3)},z=abs(oP.z); vec3 n=normalize(oN);
        for(int i=0;i<2;i++){float c=i==0?${AXLES[0].toFixed(3)}:${AXLES[1].toFixed(3)}; if(z>.5&&distance(vec2(s,oP.y),vec2(c,${WHEEL_Y}))<.374) discard;}
        vec2 uv=vec2(s/${LEN},oP.y/1.5), fr=vec2(z,oP.y);
        // sample everything first: mip levels stay defined across the branches
        vec3 a=texture2D(m_side,uv).rgb,al=texture2D(m_sideLamp,uv).rgb,f=texture2D(m_front,fr).rgb,fl=texture2D(m_frontLamp,fr).rgb,
             r=texture2D(m_rear,fr).rgb,rl=texture2D(m_rearLamp,fr).rgb,t=texture2D(m_top,vec2(s/${LEN},z)).rgb;
        if(abs(n.z)>.5&&abs(n.z)>abs(n.x)*.8){mk=a;lp=al;} else if(n.x<-.42&&s<.6){mk=f;lp=fl;} else if(n.x>.42&&s>4.5){mk=r;lp=rl;} else {mk=t;lp=vec3(0.);}
        float lamp=max(lp.r,lp.g);
        diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.006,.007,.008),max(mk.r,mk.g));
        diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.78),mk.b);
        diffuseColor.rgb=mix(diffuseColor.rgb,lp.r>lp.g?vec3(.16,.0,.004):vec3(.5),lamp); }`)
      .replace('#include <roughnessmap_fragment>', '#include <roughnessmap_fragment>\nroughnessFactor=mix(mix(mix(roughnessFactor,.03,mk.r),.5,mk.g),.16,mk.b);')
      .replace('#include <metalnessmap_fragment>', '#include <metalnessmap_fragment>\nmetalnessFactor=mix(mix(metalnessFactor,0.,max(mk.r,mk.g)),1.,mk.b);')
      .replace('#include <emissivemap_fragment>', '#include <emissivemap_fragment>\ntotalEmissiveRadiance+=lampOn*(vec3(1.1,.004,.012)*lp.r*lp.r+vec3(2.2,2.4,2.7)*lp.g);')
      .replace('#include <opaque_fragment>', '#include <opaque_fragment>\nif(!gl_FrontFacing) gl_FragColor=vec4(.002,.002,.003,1.);');
  };
  return m;
}

function wheel() {
  const g = new THREE.Group();
  const metal = new THREE.MeshStandardMaterial({color: '#d3d7db', metalness: .9, roughness: .34}), dark = new THREE.MeshStandardMaterial({color: '#0b0c0d', metalness: .4, roughness: .55});
  const rubber = new THREE.MeshStandardMaterial({color: '#0a0a0b', roughness: .82});
  const lathe = (pts, mat) => { const m = new THREE.Mesh(new THREE.LatheGeometry(pts.map(p => new THREE.Vector2(p[0], p[1])), 96), mat); m.rotation.x = Math.PI / 2; mat.side = THREE.DoubleSide; g.add(m); };
  lathe([[.255, .118], [.27, .128], [.3, .13], [.325, .118], [.34, .095], [.343, 0], [.34, -.1], [.27, -.12]], rubber);
  lathe([[.258, .118], [.254, .126], [.243, .122], [.238, .09], [.225, -.1]], metal);
  lathe([[.24, .02], [0, .02]], dark);
  const disc = new THREE.Mesh(new THREE.CylinderGeometry(.165, .165, .02, 64), new THREE.MeshStandardMaterial({color: '#5d6165', metalness: 1, roughness: .4})); disc.rotation.x = Math.PI / 2; disc.position.z = .035; g.add(disc);
  const sp = new THREE.Shape(); sp.moveTo(-.014, .03); sp.lineTo(-.011, .243); sp.lineTo(.013, .243); sp.lineTo(.014, .03);
  const geo = new THREE.ExtrudeGeometry(sp, {depth: .022, bevelEnabled: true, bevelSize: .004, bevelThickness: .006, bevelSegments: 3});
  const spokes = new THREE.Group();
  for (let i = 0; i < 5; i++) for (const o of [-.17, .17]) { const m = new THREE.Mesh(geo, metal); m.rotation.z = i * Math.PI * .4 + o; m.position.z = .086; spokes.add(m); }
  const hub = new THREE.Mesh(new THREE.CylinderGeometry(.034, .05, .03, 40), metal); hub.rotation.x = Math.PI / 2; hub.position.z = .108; spokes.add(hub);
  g.add(spokes); g.userData.spin = spokes; spokes.name = 'spin';
  return g;
}

function buildCar(paint) {
  const car = new THREE.Group(), body = new THREE.Mesh(bodyGeometry(), bodyMaterial(paint)), wheels = [], caps = [];
  car.add(body);
  const black = new THREE.MeshBasicMaterial({color: '#020203', side: THREE.DoubleSide});
  for (const s of AXLES) {
    const well = new THREE.Mesh(new THREE.CylinderGeometry(.39, .39, 1.36, 48), black); well.rotation.x = Math.PI / 2; well.position.set(s - LEN / 2, WHEEL_Y + .01, 0); car.add(well);
    for (const d of [1, -1]) { const w = wheel(); w.position.set(s - LEN / 2, WHEEL_Y, d * .79); if (d < 0) w.rotation.y = Math.PI; car.add(w); w.userData.spin.userData.dir = d; wheels.push(w.userData.spin); }
  }
  const cap = new THREE.SphereGeometry(1, 40, 28);
  for (const d of [1, -1]) {
    const m = new THREE.Mesh(cap, new THREE.MeshPhysicalMaterial({color: paint, metalness: .55, roughness: .34, clearcoat: 1})); m.scale.set(.075, .062, .115); m.position.set(1.86 - LEN / 2, 1.045, d * .985); m.rotation.y = d * .22; car.add(m); caps.push(m);
    const arm = new THREE.Mesh(new THREE.BoxGeometry(.05, .02, .14), black); arm.position.set(1.87 - LEN / 2, 1.0, d * .9); car.add(arm);
  }
  return {car, wheels, lampOn: body.material.userData.u.lampOn, setPaint: c => [body, ...caps].forEach(m => m.material.color.set(c)), setPlate() {}};
}

// Photo studio: one long softbox overhead, strips either side, black everywhere else.
function studio(renderer) {
  const sc = new THREE.Scene(); sc.background = new THREE.Color('#050506');
  const box = (w, h, x, y, z, k, tint = '#fff') => { const m = new THREE.Mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshBasicMaterial({color: new THREE.Color(tint).multiplyScalar(k), side: THREE.DoubleSide})); m.position.set(x, y, z); m.lookAt(0, .5, 0); sc.add(m); };
  box(11, 1.5, 0, 7, 1.2, 6); box(12, 1.1, 0, 3.4, 8, 5.5); box(14, .5, 0, .9, 9, 1.6); box(8, 1.4, 0, 4, -8, 7);
  box(2.4, 4, -8, 2.6, 5, 4.5, '#eaf2ff'); box(1.4, 4, 9, 2.5, -2, 5, '#fff1e6');
  const floor = new THREE.Mesh(new THREE.CircleGeometry(20, 32), new THREE.MeshBasicMaterial({color: '#0b0c0e'})); floor.rotation.x = -Math.PI / 2; floor.position.y = -.4; sc.add(floor);
  const p = new THREE.PMREMGenerator(renderer), t = p.fromScene(sc, .015).texture; p.dispose();
  return t;
}

// Sorts a mesh's separate pieces into groups: pick(centre, low corner, high corner) names the group each piece belongs to.
function pieces(g, pick) {
  const P = g.attributes.position.array, ix = g.index.array, seen = new Map(), up = [], root = i => { while (up[i] !== i) i = up[i] = up[up[i]]; return i; };
  for (let i = 0; i < P.length / 3; i++) { const k = P[i * 3] + ',' + P[i * 3 + 1] + ',' + P[i * 3 + 2]; if (!seen.has(k)) seen.set(k, i); up[i] = seen.get(k); }
  for (let i = 0; i < ix.length; i += 3) { up[root(ix[i])] = root(ix[i + 1]); up[root(ix[i + 1])] = root(ix[i + 2]); }
  const box = new Map(), out = {}, name = new Map();
  for (const v of ix) { const k = root(v), b = box.get(k) || box.set(k, [[9, 9, 9], [-9, -9, -9]]).get(k); for (let j = 0; j < 3; j++) { b[0][j] = Math.min(b[0][j], P[v * 3 + j]); b[1][j] = Math.max(b[1][j], P[v * 3 + j]); } }
  for (const [k, [lo, hi]] of box) name.set(k, pick(lo.map((v, j) => (v + hi[j]) / 2), lo, hi));
  for (let i = 0; i < ix.length; i += 3) (out[name.get(root(ix[i]))] ??= []).push(ix[i], ix[i + 1], ix[i + 2]);
  return Object.fromEntries(Object.entries(out).map(([n, list]) => { const h = new THREE.BufferGeometry(); for (const a in g.attributes) h.setAttribute(a, g.attributes[a]); h.setIndex(list); return [n, h]; }));
}
// Lower bumper: the fog lamp surrounds are gloss black and the two bars across each are chrome; the insert between the tailpipes is black.
const bumper = ([x, y], lo, hi) => lo[0] > 2.1 && hi[1] < .45 ? 'diffuser' : x > -1.95 || hi[1] > .45 || lo[1] < .28 || lo[2] * hi[2] < 0 ? 'paint' : hi[1] - lo[1] < .02 ? 'bars' : 'surround';
const cabin = ([x, y, z], lo, hi) => hi[1] > 1.3 && hi[0] - lo[0] > 1.5 ? 'roof' : lo[0] > -.6 && hi[0] < -.3 && lo[1] > .65 && z > .15 && hi[1] < 1.12 ? 'wheel'
  : lo[0] > -.5 && x < .42 && hi[0] < .5 && Math.abs(z) > .1 && hi[1] < 1.24 && Math.abs(z) < .5 ? (z > 0 ? 'left' : 'right') : lo[0] > .38 && hi[1] < 1.25 && hi[0] < 1.3 ? 'rear' : 'shell';

// Repaints part of a material by position on the car (oP, metres). `k` is how much of the pixel turns black, `rough` its finish.
function trim(m, glsl, rough) {
  m.onBeforeCompile = sh => {
    sh.vertexShader = sh.vertexShader.replace('#include <common>', '#include <common>\nvarying vec3 oP;').replace('#include <begin_vertex>', '#include <begin_vertex>\noP=position;');
    sh.fragmentShader = sh.fragmentShader.replace('#include <common>', '#include <common>\nvarying vec3 oP;float cutK;')
      .replace('#include <color_fragment>', `#include <color_fragment>\n{float k=0.;${glsl} cutK=k;diffuseColor.rgb=mix(diffuseColor.rgb,vec3(.006,.007,.008),k);}`)
      .replace('#include <roughnessmap_fragment>', `#include <roughnessmap_fragment>\nroughnessFactor=mix(roughnessFactor,${rough},cutK);`)
      .replace('#include <metalnessmap_fragment>', '#include <metalnessmap_fragment>\nmetalnessFactor*=1.-cutK;');
  };
  m.customProgramCacheKey = () => glsl + rough; return m;
}
// Number plates: one picture shared by front and rear. Styles: [name, plate, letters].
const PLATES = [['Black', '#0b0c0e', '#f4f5f6'], ['White', '#f1f2f0', '#101113'], ['Yellow', '#f0c21c', '#101113']];
function plateArt() {
  const c = document.createElement('canvas'), g = c.getContext('2d'), t = new THREE.CanvasTexture(c); c.width = 1024; c.height = 224; t.colorSpace = THREE.SRGBColorSpace; t.anisotropy = 8;
  return {t, set(text, style = 0) {
    const [, bg, fg] = PLATES[style]; g.fillStyle = text ? bg : '#0b0c0e'; g.fillRect(0, 0, 1024, 224); g.fillStyle = g.strokeStyle = fg; g.textAlign = 'center'; g.textBaseline = 'middle';
    if (text) { g.lineWidth = 5; g.strokeRect(20, 20, 984, 184); g.font = '700 158px "Arial Narrow", Arial, sans-serif'; g.fillText(text, 512, 120, 900); } t.needsUpdate = true; }};
}

/* The real A6 model (a6-model.js), when that file is present. The code-built car above stands in without it.
   The file is not in the public repository. Same axes, length and axle positions as the stand-in. */
function realCar(paint) {
  const raw = Uint8Array.from(atob(A6.data), c => c.charCodeAt(0)).buffer; delete A6.data;
  const std = o => new THREE.MeshPhysicalMaterial({side: THREE.DoubleSide, ...o});
  const glass = (color, opacity, o) => std({color, opacity, transparent: true, depthWrite: false, roughness: .03, metalness: 0, clearcoat: 1, side: THREE.FrontSide, ...o});
  const skin = std({color: paint, metalness: .42, roughness: .32, clearcoat: 1, clearcoatRoughness: .04, envMapIntensity: 1.2});
  // A small glass sunroof with a fine seam round it. Mirror housings: paint on the upper part, black lower lip, foot and window corner.
  trim(skin, 'vec2 q=abs(vec2(oP.x-.02,oP.z))-vec2(.27,.40)+.06;float d=length(max(q,0.))+min(max(q.x,q.y),0.)-.06,w=fwidth(d);k=step(1.3,oP.y)*(1.-smoothstep(-w,w,d));', '.03');
  const cap = trim(std({color: paint, metalness: .42, roughness: .32, clearcoat: 1, clearcoatRoughness: .04, envMapIntensity: 1.2}), 'float s=oP.y-1.012-.10*(abs(oP.z)-.92),w=fwidth(s);k=max(1.-smoothstep(-w,w,s),1.-smoothstep(.815,.82,abs(oP.z)));', '.35');
  const chrome = std({color: '#dfe2e5', metalness: 1, roughness: .16}), black = std({color: '#07080a', roughness: .45}), satin = std({color: '#0c0d0f', roughness: .5}), gloss = std({color: '#060708', roughness: .12, clearcoat: 1});
  const rim = std({color: '#c9cdd1', metalness: .9, roughness: .3}), white = std({color: '#ffffff', roughness: .3, emissive: '#eaf2ff'}), red = std({color: '#5a0208', roughness: .3, emissive: '#ff0a14'});
  const MAT = {Body_paint: skin, Mirror: cap, Chrome: chrome, Exhaust: chrome, Rear_logo: chrome, Trunk_emblems: chrome, Fog_light: std({color: '#23262a', metalness: .7, roughness: .22}),
    Headlight: std({color: '#4a4e53', metalness: .85, roughness: .28}), Led_stripe_glass: white, blinker_glass: std({color: '#8d8f92', roughness: .2}),
    Headlight_glass: glass('#dfe8f0', .12), Rear_light_glass: glass('#8c0008', .34), Rear_light: std({color: '#1c0204', roughness: .35}), Rear_light_stripe: red,
    Glass: glass('#05080a', .8, {side: THREE.DoubleSide}), Interior: std({color: '#0b0c0d', roughness: .8}), Rim: rim, Disc: std({color: '#6a6e72', metalness: 1, roughness: .38}), Caliper: std({color: '#3a3d40', metalness: .5, roughness: .5}),
    Tire: std({color: '#0a0a0b', roughness: .85}), grill: gloss, grill_plane: black, Plastic: gloss};
  const car = new THREE.Group(), meshes = {}, wheels = [], corner = ['Rim', 'Tire', 'Disc', 'Caliper'], hub = [AXLES[1] - LEN / 2, WHEEL_Y + .006];
  for (const m of A6) {
    const q = new Uint16Array(raw, m.p, m.n * 3), pos = new Float32Array(q.length), g = new THREE.BufferGeometry();
    for (let i = 0; i < q.length; i++) pos[i] = m.lo[i % 3] + q[i] / 65535 * m.size;
    g.setAttribute('position', new THREE.BufferAttribute(pos, 3)); g.setAttribute('normal', new THREE.BufferAttribute(new Int8Array(raw, m.q, m.n * 3), 3, true));
    g.setIndex(new THREE.BufferAttribute(new (m.big ? Uint32Array : Uint16Array)(raw, m.x, m.i), 1));
    meshes[m.name] = new THREE.Mesh(g, MAT[m.name] || black);
    const split = {Body_paint: [bumper, {surround: gloss, bars: chrome, diffuser: satin}], Interior: [cabin, {}], Mirror: [([x], lo) => lo[0] > -.65 ? 'glass' : 'cap', {glass: gloss}]}[m.name];
    if (split) for (const [n, h] of Object.entries(pieces(g, split[0]))) { const q = new THREE.Mesh(h, split[1][n] || MAT[m.name]); q.name = m.name + ' ' + n; car.add(q); }
    else if (!corner.includes(m.name)) { meshes[m.name].name = m.name; car.add(meshes[m.name]); }
  }
  // Wheel centre measured from the rim itself, so it spins true.
  meshes.Rim.geometry.computeBoundingBox(); const b = meshes.Rim.geometry.boundingBox; hub[0] = (b.min.x + b.max.x) / 2; hub[1] = (b.min.y + b.max.y) / 2;
  for (const n of corner) meshes[n].geometry.translate(-hub[0], -hub[1], 0);
  for (const x of [hub[0] - (AXLES[1] - AXLES[0]), hub[0]]) for (const d of [1, -1]) {
    const c = new THREE.Group(), spin = new THREE.Group(); spin.name = 'spin'; spin.userData.dir = 1;
    spin.add(meshes.Rim.clone(), meshes.Tire.clone(), meshes.Disc.clone()); c.add(spin, meshes.Caliper.clone());
    c.position.set(x, hub[1], 0); c.scale.z = d; car.add(c); wheels.push(spin);
  }
  // The plates: the picture is laid over each one flat, front read from the front and rear from the rear.
  const art = plateArt(), tag = new THREE.MeshStandardMaterial({map: art.t, roughness: .45, side: THREE.DoubleSide});
  for (const [n, d] of [['front_plate', 1], ['Rear_plate', -1]]) {
    const o = meshes[n], g = o.geometry, p = g.attributes.position; g.computeBoundingBox(); const {min, max} = g.boundingBox, uv = new Float32Array(p.count * 2);
    for (let i = 0; i < p.count; i++) { const u = (p.getZ(i) - min.z) / (max.z - min.z); uv[i * 2] = d > 0 ? u : 1 - u; uv[i * 2 + 1] = (p.getY(i) - min.y) / (max.y - min.y); }
    g.setAttribute('uv', new THREE.BufferAttribute(uv, 2)); o.material = tag;
  }
  art.set('');
  const lampOn = {set value(v) { white.emissiveIntensity = 7 * v; red.emissiveIntensity = 7 * v; }}; lampOn.value = 1;
  return {car, wheels, lampOn, setPaint: c => { skin.color.set(c); cap.color.set(c); }, setPlate: art.set};
}
