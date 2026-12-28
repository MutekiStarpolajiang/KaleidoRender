"""diffrender：一个教学用的可微软光栅化渲染器（纯 PyTorch）。"""
from .mesh import load_obj, normalize, vertex_cluster, face_normals, edge_index
from .rasterizer import rodrigues, look_at, intrinsics, project, soft_rasterize, hard_rasterize, shade_faces
from .losses import silhouette_iou_loss, iou_score, photometric_loss

__all__ = [
    "load_obj", "normalize", "vertex_cluster", "face_normals", "edge_index",
    "rodrigues", "look_at", "intrinsics", "project", "soft_rasterize", "hard_rasterize", "shade_faces",
    "silhouette_iou_loss", "iou_score", "photometric_loss",
]
