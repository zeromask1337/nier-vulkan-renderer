"""Operations on sorted command traces. Windows are half-open in nanoseconds."""
from bisect import bisect_left,bisect_right
from itertools import accumulate

class Intervals:
    def __init__(self, spans):
        self.items=sorted(spans)
        if any(end<begin for begin,end,*_ in self.items):
            raise ValueError("span ends before it starts")
        self.starts=[r[0] for r in self.items]
        self.latest=list(accumulate((r[1] for r in self.items),max))

    def overlap(self, begin, end, tid=None, other=False):
        if begin>=end:
            return
        start=bisect_right(self.latest,begin)
        stop=bisect_left(self.starts,end)
        for i in range(start,stop):
            t,b,thread,*args=self.items[i]
            if tid is not None and (thread==tid)==other:
                continue
            if min(end,b)>max(begin,t):
                yield (max(begin,t),min(end,b),thread,*args)

    def peak(self, begin, end, tid=None, other=False):
        return max((b-t for t,b,*_ in self.overlap(begin,end,tid,other)),default=0)

    def starts_in(self, begin, end, tid=None):
        a,b=bisect_left(self.starts,begin),bisect_left(self.starts,end)
        if tid is None:
            return b-a
        return sum(self.items[j][2]==tid for j in range(a,b))
