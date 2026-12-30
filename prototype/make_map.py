#!/usr/bin/env python3
"""Turn an OpenStreetMap extract (Overpass JSON, "out body geom") into the small map.js the Drive home style uses.

    python3 make_map.py extract.json > map.js

Output is in decimetres around the area's centre: x east, y north. Data (c) OpenStreetMap contributors, ODbL.
"""
import heapq, json, math, sys
from collections import defaultdict

# Streets the loop passes, in order of travel.
VIA = ['Harderstraße', 'Schrannenstraße', 'Kreuzstraße', 'Am Bachl']
WIDTH = {'secondary': 9, 'secondary_link': 7, 'tertiary': 8, 'primary': 10}
COST = {'secondary': 1.6, 'tertiary': 1.4, 'residential': 1, 'unclassified': 1, 'living_street': 1.5}  # favours built-up streets


def simplify(p, e):
    if len(p) < 3: return p
    (ax, ay), (bx, by) = p[0], p[-1]; L = math.hypot(bx - ax, by - ay)
    d = [abs((bx - ax) * (ay - y) - (ax - x) * (by - ay)) / L if L > .01 else math.hypot(x - ax, y - ay) for x, y in p]
    k = max(range(len(p)), key=d.__getitem__)
    return [p[0], p[-1]] if d[k] < e else simplify(p[:k + 1], e)[:-1] + simplify(p[k:], e)


def ring(p, e):                      # closed outline, without the repeated last point, anticlockwise
    h = len(p) // 2; q = (simplify(p[:h + 1], e)[:-1] + simplify(p[h:], e))[:-1]
    return q if area(q) > 0 else q[::-1]


def area(q): return sum(q[i - 1][0] * q[i][1] - q[i][0] * q[i - 1][1] for i in range(len(q))) / 2


def height(t):
    for k, f in (('height', 1), ('building:levels', 3.2)):
        try: return min(40, max(3, float(t[k].split()[0]) * f))
        except (KeyError, ValueError, IndexError): pass
    return 9.5                       # most buildings have no height in the data: assume three floors


def main(path):
    ways = json.load(open(path))['elements']
    pts = [g for w in ways for g in w['geometry']]
    la, lo = (sum(p[k] for p in pts) / len(pts) for k in ('lat', 'lon'))
    kx = 111320 * math.cos(math.radians(la))
    xy = lambda g: ((g['lon'] - lo) * kx, (g['lat'] - la) * 110540)
    pos, graph, named, street = {}, defaultdict(list), defaultdict(list), {}
    roads = [w for w in ways if 'highway' in w['tags']]
    for w in roads:
        t, line = w['tags'], [xy(g) for g in w['geometry']]
        pos.update(zip(w['nodes'], line)); named[t.get('name')] += w['nodes']
        one = t.get('oneway') == 'yes' or t.get('junction') == 'roundabout'
        for a, b in zip(w['nodes'], w['nodes'][1:]):
            street[a, b] = street[b, a] = t.get('name', '')
            c = math.dist(pos[a], pos[b]) * COST.get(t['highway'], 3); graph[a].append((b, c))
            if not one: graph[b].append((a, c))

    def path_to(a, goals):
        best, heap = {a: (0, None)}, [(0, a)]
        while heap:
            c, n = heapq.heappop(heap)
            if n in goals:
                out = [n]
                while best[out[-1]][1] is not None: out.append(best[out[-1]][1])
                return out[::-1]
            if c > best[n][0]: continue
            for m, d in graph[n]:
                if c + d < best.get(m, (1e9,))[0]: best[m] = (c + d, n); heapq.heappush(heap, (c + d, m))
        raise SystemExit('no way through to the next street')

    mid = [min(named[n], key=lambda k, n=n: sum(math.dist(pos[k], pos[j]) for j in named[n])) for n in VIA]
    nodes = [mid[0]]
    for m in mid[1:] + mid[:1]: nodes += path_to(nodes[-1], {m})[1:]
    nodes.pop(); i = 0                # a loop: the end is the start again
    while i < len(nodes):             # a dead-end detour (there and straight back) would make the car spin round
        if len(nodes) > 3 and nodes[i - 2] == nodes[i]:
            for k in sorted({(i - 1) % len(nodes), i}, reverse=True): nodes.pop(k)
            i = 0
        else: i += 1
    loop, step, signs = nodes + nodes[:1], [], []; line = [pos[n] for n in loop]
    for a, b, name in zip(line, line[1:], (street[e] for e in zip(loop, loop[1:]))):  # every 3 m, then smoothed so the view turns gently
        n = max(1, round(math.dist(a, b) / 3))
        if name and (not signs or signs[-1][1] != name): signs.append([len(step), name])
        step += [(a[0] + (b[0] - a[0]) * i / n, a[1] + (b[1] - a[1]) * i / n) for i in range(n)]
    N, W = len(step), [math.exp(-(i / 3) ** 2 / 2) for i in range(-8, 9)]
    route = [tuple(sum(w * step[(i + j - 8) % N][k] for j, w in enumerate(W)) / sum(W) for k in (0, 1)) for i in range(N)]

    near = lambda p, d: any(math.dist(p, r) < d for r in route[::4])
    dm = lambda q: [round(v * 10) for p in q for v in p]
    R = [[WIDTH.get(w['tags']['highway'], 5.5)] + dm(simplify([xy(g) for g in w['geometry']], .8)) for w in roads if any(near(xy(g), 90) for g in w['geometry'])]
    B = []
    for w in ways:
        if 'building' not in w['tags'] or len(w['geometry']) < 4: continue
        q = ring([xy(g) for g in w['geometry']], 1.4)
        if len(q) < 3 or area(q) < 45: continue
        c = [sum(p[k] for p in q) / len(q) for k in (0, 1)]
        if near(c, 62): B.append([round(height(w['tags']), 1)] + dm(q))
    print('// Central Ingolstadt. Map data (c) OpenStreetMap contributors, available under the Open Database License (ODbL): https://www.openstreetmap.org/copyright')
    print('// Made by make_map.py. Decimetres, x east, y north. route: x,y pairs; signs: street names, each from a route point on; roads: width in metres then x,y pairs; buildings: height in metres then x,y pairs.')
    print('const MAP = ' + json.dumps({'route': dm(route), 'signs': signs, 'roads': R, 'buildings': B}, separators=(',', ':'), ensure_ascii=False) + ';')
    print(f'route {N * 3} m, {len(R)} roads, {len(B)} buildings', file=sys.stderr)


if __name__ == '__main__': main(sys.argv[1])
