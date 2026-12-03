"""Manual editor preview with simultaneous branches and scoped join arrivals."""
from copy import deepcopy
from quest_flow import condition_result, ports


class FlowPreview:
    def __init__(self, flow):
        from quest_modules import expand_flow
        self.flow, self.owners = expand_flow(flow)
        self.flags = set()
        self.active, self.waiting, self.completed = {}, {}, set()
        self.deadlines = {}
        self.outcome = "active"
        self.finished = False
        self.enter("start", ())

    def enter(self, key, context):
        n = self.flow["nodes"][key]
        kind = n["kind"]
        if kind == "start":
            self.enter(self.flow["wires"][key]["next"], context)
        elif kind == "condition":
            complete = self.completed | {k for k, v in self.flow["nodes"].items()
                if v["kind"] == "state" and v.get("scope") == "character" and v["flag"] in self.flags}
            port = "yes" if condition_result(n, complete) else "no"
            self.enter(self.flow["wires"][key][port], context)
        elif kind == "state":
            self.completed.add(key)
            if n.get("scope") == "character":
                self.flags.add(n["flag"])
            self.enter(self.flow["wires"][key]["next"], context)
        elif kind == "parallel":
            self.waiting[n["join"]] = set(ports(n))
            for port in ports(n):
                self.enter(self.flow["wires"][key][port], (*context, (n["join"], port)))
        elif kind == "deadline":
            self.deadlines[key] = context
            self.enter(self.flow["wires"][key]["body"], (*context,(n["join"],"deadline")))
        elif kind == "deadline_end":
            if not context or context[-1][0] != key:
                raise ValueError("Idegen időkeret-lezárás.")
            self.deadlines.pop(n["deadline"],None)
            self.completed.add(key)
            self.enter(self.flow["wires"][key]["next"],context[:-1])
        elif kind == "fail":
            self.finished, self.outcome = True, "failed"
            self.active.clear()
            self.deadlines.clear()
        elif kind == "join":
            if not context or context[-1][0] != key:
                raise ValueError("A próbajáték idegen összeváró pontra érkezett.")
            self.waiting[key].remove(context[-1][1])
            if not self.waiting[key]:
                del self.waiting[key]
                self.enter(self.flow["wires"][key]["next"], context[:-1])
        elif kind == "end":
            self.finished = True
            self.outcome = "completed"
        else:
            self.active[key] = context

    def advance(self, key, port="next"):
        if key not in self.active or port not in ports(self.flow["nodes"][key]):
            raise ValueError("Csak egy aktív lépés teljesíthető a próbajátékban.")
        context = self.active.pop(key)
        if self.flow["nodes"][key]["kind"] == "task":
            self.completed.add(key)
        self.enter(self.flow["wires"][key][port], context)

    def expire(self, key):
        if key not in self.deadlines:
            raise ValueError("Csak aktív időkeret járatható le.")
        context = self.deadlines[key]
        close = self.flow["nodes"][key]["join"]
        self.active = {k:c for k,c in self.active.items() if (close,"deadline") not in c}
        self.deadlines = {k:c for k,c in self.deadlines.items() if k!=key and (close,"deadline") not in c}
        self.enter(self.flow["wires"][key]["timeout"],context)
