"""Controller geometry, evaluation gates and shared build locks."""
from pathlib import Path
import math
import os
import sys
import subprocess as sub
import tempfile
import unittest
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"lab"))
import route
from bench_lock import exclusive
from score_pilot import qualify
from pathcmp import sample

class Pilot(unittest.TestCase):
    def setUp(self):
        self.walk=[(i/10,i*.55,0.,0.,0.) for i in range(251)]
        self.path=route.Curve(self.walk)
    def test_exact(self):
        self.assertEqual(route.score(self.path,self.walk),(0,0,0,0,1))
        self.assertEqual(self.path.guide(6.,33.,0.,0.,"w"),(0.,0.,0.))
    def test_lateral_sign(self):
        for k,sign in [("w",-1),("s",1)]:
            delta,lateral,arc=self.path.guide(6.,33.,.5,0.,k)
            self.assertAlmostEqual(lateral,-.5)
            self.assertEqual(math.copysign(1,delta),sign)
            self.assertEqual(arc,0.)
    def test_arc_never_changes_score(self):
        diff,_,arc=self.path.guide(6.,34.,0.,0.,"w")
        self.assertGreater(arc,0.)
        self.assertAlmostEqual(diff,0.)
        self.assertEqual(self.path.error(6.,34.,0.,0.,0.),(1.,0.))
    def test_qualification(self):
        ok=(0,1,"complete",())
        bad=(0,0,"aborted",None)
        self.assertFalse(qualify([ok]*19))
        self.assertTrue(qualify([ok]*19+[bad]))
        self.assertFalse(qualify([ok]*18+[bad,bad]))
        self.assertFalse(qualify([bad,bad]+[ok]*20))
    def test_between_polls(self):
        import contextlib, gzip, io, dense_route, shutil
        with tempfile.TemporaryDirectory() as work:
            folder=Path(work)/"batch"/"00"
            folder.mkdir(parents=True)
            reference=Path(work)/"reference"
            rows=list(range(501))
            def write(name,s):
                with gzip.open(folder/(name+".csv.gz"),"wt") as f:f.write(s)
            write("summary","start\n0\n")
            write("gate","match,result\n1,complete\n")
            write("frames","frame,mono_ns\n"+"".join(f"{i},{i*50000000}\n" for i in rows))
            with patch.object(dense_route,"REFERENCE",reference),contextlib.redirect_stdout(io.StringIO()):
                # An exact linear reference on the 10 Hz scoring timeline.
                for spike in (0.,2.501):
                    write("camera","frame,x,y,z,fx,fz\n"+"".join(
                        f"{i},{i*.275},0,{spike if i==101 else 0},1,0\n" for i in rows))
                    if not spike:shutil.copytree(folder,reference)
                    self.assertEqual(route.score(self.path,sample(folder))[-1],1)
                    metrics,=dense_route.check(folder.parent)
                    self.assertAlmostEqual(metrics[-1],spike)
                    self.assertEqual(metrics[1],int(spike==0.))
                (folder/"camera.csv.gz").unlink()
                self.assertEqual(dense_route.check(folder.parent)[0][1:3],(0,"incomplete"))
    def test_strict_gate(self):
        for e,want in [(2.5,1),(2.500001,0)]:
            other=self.walk[:];other[80]=(8.,44.,e,0.,0.)
            self.assertEqual(route.score(self.path,other)[-1],want)
    def test_pause(self):
        p=route.Curve([(i/10,0.,2.,0.,0.) for i in range(251)])
        self.assertEqual(p.guide(11.6,0.,2.,0.,"s"),(0.,0.,0.))
    def test_invalid(self):
        with self.assertRaises(ValueError):self.path.error(1.,math.nan,0.,0.,1.)
        with self.assertRaises(ValueError):route.score(self.path,self.walk[:-1])
    def test_real_gate(self):
        reference = ROOT.parent / "nvr22/results/pacing/v197Steer_01"
        previous = ROOT.parent / "nvr2/results/v193Bmove"
        if (os.environ.get("NVR_TEST_SOURCE_ONLY") == "1"
                and not any(os.path.lexists(p) for p in (reference, previous))):
            self.skipTest("Historical route captures unavailable in source checkout")
        ref=sample(reference)
        curve=route.Curve(ref)
        self.assertEqual(route.score(curve,ref),(0,0,0,0,1))
        old=sample(previous)
        result=route.score(curve,old)
        self.assertEqual(result[-1],0)
        self.assertAlmostEqual(result[1],3.083285447637)
    def test_lock(self):
        with tempfile.TemporaryDirectory() as d,patch("bench_lock.builds",return_value=[]):
            path=str(Path(d)/"file")
            with exclusive(path):
                self.assertEqual(sub.call(["flock","-s","-n",path,"true"]),1)
                with self.assertRaises(BlockingIOError):
                    with exclusive(path):self.fail("Concurrent benchmark")
            self.assertEqual(sub.call(["flock","-s","-n",path,"true"]),0)
    def test_busy(self):
        with tempfile.TemporaryDirectory() as d,patch("bench_lock.builds",return_value=["cc1"]):
            with self.assertRaises(RuntimeError):
                with exclusive(Path(d)/"file"):self.fail("Ignored active compiler")
if __name__=="__main__":unittest.main()
