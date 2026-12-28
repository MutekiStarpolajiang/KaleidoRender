"""损失函数：软轮廓 IoU、带掩码的光度损失。"""
import torch


def silhouette_iou_loss(mask_pred, mask_gt, eps=1e-6):
    """1 - soft IoU，mask ∈ [0,1]（预测可软、目标可硬）。"""
    inter = (mask_pred * mask_gt).sum()
    union = mask_pred.sum() + mask_gt.sum() - inter
    return 1.0 - inter / (union + eps)


def iou_score(mask_pred, mask_gt, thresh=0.5):
    """评估用硬 IoU。"""
    p = mask_pred > thresh
    g = mask_gt > thresh
    inter = (p & g).sum().float()
    union = (p | g).sum().float()
    return (inter / (union + 1e-6)).item()


def photometric_loss(color_pred, color_gt, mask_gt, eps=1e-6):
    """只在目标轮廓内的 L1 光度损失。"""
    w = mask_gt[..., None]
    return ((color_pred - color_gt).abs() * w).sum() / (w.sum() * 3.0 + eps)
