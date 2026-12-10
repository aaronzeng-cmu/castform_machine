"""C4 frame clock and decision state. Frame indices start at zero."""
from collections import deque
from . import config as c


class Decision:
    def __init__(self, threshold=c.THRESHOLD, gate_db=c.GATE_DB, abs_min_db=c.ABS_MIN_DB):
        self.threshold = threshold
        self.gate_db = gate_db
        self.abs_min_db = abs_min_db
        self.frame = -1
        self.floor = None
        self.energies = deque(maxlen=c.GATE_WINDOW)
        self.last_muted = -c.FRAMES
        self.cooldown = self.streak = 0

    def push(self, E, muted, enabled, prob_fn):
        self.frame += 1
        if self.floor is None or E < self.floor:
            self.floor = E
        else:
            self.floor += c.FLOOR_RISE
        self.energies.append(E)
        if muted:
            self.last_muted = self.frame
        cooling = self.cooldown > 0
        if cooling and not muted:
            self.cooldown -= 1
        due = self.frame >= c.FRAMES-1 and (self.frame-c.FRAMES+1) % c.EVAL_STEP == 0
        event = dict(frame=self.frame, due=due, gateOpen=False, evaluated=False, trigger=False, p=None)
        if due:
            gate = bool(max(self.energies) >= max(self.floor + self.gate_db, self.abs_min_db))
            event["gateOpen"] = gate
            if enabled and self.frame-self.last_muted >= c.FRAMES and not cooling and gate:
                p = prob_fn()
                event.update(evaluated=True, p=p)
                score = p[c.SNEEZE] if hasattr(p, "__len__") else p
                self.streak = self.streak + 1 if score >= self.threshold else 0
                if self.streak == c.HITS:
                    self.cooldown = c.COOLDOWN
                    event["trigger"] = True
                    self.streak = 0
            else:
                self.streak = 0
        return event
