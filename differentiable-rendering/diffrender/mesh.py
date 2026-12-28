"""网格工具：OBJ 加载、归一化、顶点聚类简化、面法线。"""
import numpy as np


def load_obj(path):
    """读取 OBJ（v + f，多边形按扇形三角化），返回 verts (V,3) float32、faces (F,3) int64。"""
    verts, faces = [], []
    with open(path) as f:
        for line in f:
            if line.startswith("v "):
                verts.append([float(x) for x in line.split()[1:4]])
            elif line.startswith("f "):
                idx = [int(tok.split("/")[0]) - 1 for tok in line.split()[1:]]
                for i in range(1, len(idx) - 1):
                    faces.append([idx[0], idx[i], idx[i + 1]])
    return np.asarray(verts, np.float32), np.asarray(faces, np.int64)


def normalize(verts):
    """居中到原点，并把最长边缩放到 1。"""
    v = verts - 0.5 * (verts.min(0) + verts.max(0))
    extent = float((v.max(0) - v.min(0)).max())
    return v / max(extent, 1e-8)


def vertex_cluster(verts, faces, res=10):
    """顶点聚类简化：把包围盒划成 res×res×res 网格，同格顶点合并为一个（取平均）。

    把 1.5 万面的 CAD 网格压到几百面，才能让"像素 × 三角形"的可微软光栅化塞进显存。
    """
    mn, mx = verts.min(0), verts.max(0)
    cell = (mx - mn) / res
    idx = np.clip(np.floor((verts - mn) / np.maximum(cell, 1e-8)).astype(int), 0, res - 1)
    key = idx[:, 0] + idx[:, 1] * res + idx[:, 2] * res * res
    uniq, inv = np.unique(key, return_inverse=True)
    vn = np.zeros((len(uniq), 3), np.float64)
    cnt = np.zeros(len(uniq))
    np.add.at(vn, inv, verts)
    np.add.at(cnt, inv, 1)
    vn = (vn / cnt[:, None]).astype(np.float32)

    fn = inv[faces]
    keep = (fn[:, 0] != fn[:, 1]) & (fn[:, 1] != fn[:, 2]) & (fn[:, 0] != fn[:, 2])
    fn = np.sort(fn[keep], axis=1)                 # 去重（同三个顶点只留一个三角形）
    _, ui = np.unique(fn, axis=0, return_index=True)
    fn = fn[np.sort(ui)]

    # 去掉退化成零面积的三角形
    a, b, c = vn[fn[:, 0]], vn[fn[:, 1]], vn[fn[:, 2]]
    area2 = np.linalg.norm(np.cross(b - a, c - a), axis=1)
    fn = fn[area2 > 1e-8]
    return vn, fn.astype(np.int64)


def face_normals(verts, faces):
    """单位面法线 (F,3)，numpy 版本。"""
    v0, v1, v2 = verts[faces[:, 0]], verts[faces[:, 1]], verts[faces[:, 2]]
    n = np.cross(v1 - v0, v2 - v0)
    return n / (np.linalg.norm(n, axis=1, keepdims=True) + 1e-12)


def edge_index(faces):
    """返回无向边的两个端点数组 (E,), (E,)：用于拉普拉斯正则。"""
    e = np.concatenate([faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]]], 0)
    e = np.sort(e, axis=1)
    return np.unique(e, axis=0)
