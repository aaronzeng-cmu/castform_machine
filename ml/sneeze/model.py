"""C2 training network and C3 folded, channel-major reference inference."""
import numpy as np
import torch
from torch import nn

from . import config as c


class SneezeNet(nn.Module):
    def __init__(self, widths=c.WIDTHS):
        super().__init__()
        self.widths = tuple(widths)
        if len(widths) != 4 or min(widths) <= 0:
            raise ValueError("expected four positive channel widths")
        self.layers = nn.ModuleDict()

        def add(name, cin, cout, kernel, stride, groups=1):
            self.layers[name] = nn.Sequential(
                nn.Conv2d(cin, cout, kernel, stride, kernel//2, groups=groups, bias=False),
                nn.BatchNorm2d(cout), nn.ReLU())

        add("Conv0", 1, widths[0], c.KERNEL, c.CONV0_STRIDE)
        for i, (cin, cout, stride) in enumerate(zip(widths, (*widths[1:], widths[-1]), c.BLOCK_STRIDES), 1):
            add(f"B{i}Dw", cin, cin, c.KERNEL, stride, cin)
            add(f"B{i}Pw", cin, cout, 1, 1)
        self.fc = nn.Linear(2*widths[-1], len(c.CLASSES))

    def logits(self, x):
        for layer in self.layers.values():
            x = layer(x)
        return self.fc(torch.cat((x.mean(dim=(-2, -1)), x.amax(dim=(-2, -1))), dim=1))

    def forward(self, x):
        return self.logits(x).softmax(dim=1)


@torch.no_grad()
def fold_batchnorm(model):
    arrays = {}
    for name, (conv, bn, _) in model.layers.items():
        scale = bn.weight / (bn.running_var + bn.eps).sqrt()
        weight = (conv.weight * scale[:, None, None, None]).cpu().numpy()
        if name.endswith("Dw"):
            weight = weight[:, 0]
        elif name.endswith("Pw"):
            weight = weight[:, :, 0, 0]
        arrays["k"+name+"W"] = weight
        arrays["k"+name+"B"] = (bn.bias - bn.running_mean * scale).cpu().numpy()
    arrays["kFcW"] = model.fc.weight.detach().cpu().numpy().copy()
    arrays["kFcB"] = model.fc.bias.detach().cpu().numpy().copy()
    return arrays


def numpy_forward(z, weights):
    """One [time, mel] normalized window -> six softmax probabilities."""
    def activate(name, x):
        return np.maximum(x + weights["k"+name+"B"][:, None, None], 0)

    def patches(x, stride):
        border = c.KERNEL//2
        x = np.pad(x, ((0, 0), (border, border), (border, border)))
        views = np.lib.stride_tricks.sliding_window_view(x, (c.KERNEL, c.KERNEL), axis=(1, 2))
        return views[:, ::stride, ::stride]

    x = patches(np.asarray(z, dtype=np.float64)[None], c.CONV0_STRIDE)
    x = activate("Conv0", np.einsum("chwkl,ockl->ohw", x, weights["kConv0W"]))
    for i, stride in enumerate(c.BLOCK_STRIDES, 1):
        dw, pw = f"B{i}Dw", f"B{i}Pw"
        x = activate(dw, np.einsum("chwkl,ckl->chw", patches(x, stride), weights["k"+dw+"W"]))
        x = activate(pw, np.einsum("oc,chw->ohw", weights["k"+pw+"W"], x))
    pooled = np.concatenate((x.mean(axis=(1, 2)), x.max(axis=(1, 2))))
    logits = weights["kFcW"] @ pooled + weights["kFcB"]
    exp = np.exp(logits - logits.max())
    return exp / exp.sum()
