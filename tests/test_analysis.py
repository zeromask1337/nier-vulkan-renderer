"""Small analytic fixtures for the 120 FPS lab. No Vulkan, game or NVML required."""
import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import pacing

def poll(t,n=10):
    return dict(mono_ns=str(t),probe_ns=str(n))

class Deadlines(unittest.TestCase):
    def test_exact_budget_and_streak(self):
        m=pacing.metrics([8.,pacing.BUDGET,10.,11.,6.,13.])
        self.assertEqual((m['late'],m['long'],m['streak']),(3,1,2))
        self.assertAlmostEqual(m['excess'],9.)

    def test_excludes_touching_boundaries(self):
        g=[poll(10),poll(90),poll(300),poll(356)]
        self.assertEqual(pacing.samples_in_window('edge',g,100,300),(g[1:3],[]))

    def test_rejects_straddling_poll(self):
        for x in [poll(91),poll(150),poll(299),poll(10,300)]:
            with self.assertRaisesRegex(ValueError,'inside'):
                pacing.samples_in_window('edge',[poll(0),x,poll(310)],100,300)

    def test_missing_or_stale(self):
        cases=[[],[poll(0)],[poll(1000)],[poll(0),poll(600000012)]]
        for g in cases:
            with self.assertRaises(ValueError):
                pacing.samples_in_window('edge',g,600000011,600000012)

    def test_checks_polling_arm(self):
        with self.assertRaises(ValueError):
            pacing.samples_in_window('50ms',[poll(0)],0,200000000)
        control=[poll(0),poll(50),poll(105),poll(300)]
        self.assertEqual(pacing.samples_in_window('50ms',control,51,170),
                         (control[1:3],control[1:3]))

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"lab"/"n195"))
from intervals import Intervals
from lean import calibrate
from sysprobe_report import summary as host_summary

class TimestampTests(unittest.TestCase):
    def test_straddles_and_nested_workers(self):
        tree=Intervals([(0,40,1),(3,4,1),(16,25,2),(22,22,2),(25,33,2)])
        self.assertEqual(tree.peak(18,30,1),12)
        self.assertEqual(tree.peak(18,30,1,True),7)
        self.assertEqual(list(tree.overlap(18,25,1,True)),[(18,25,2)])
        self.assertEqual(tree.peak(40,42),0)
        self.assertEqual(tree.starts_in(18,30),2)
        self.assertEqual(tree.starts_in(18,30,1),0)
        self.assertEqual(tree.starts_in(25,33,2),1)
        with self.assertRaises(ValueError):Intervals([(10,3,4)])

    def test_recover_clock_reject_bracket(self):
        values=[(i*2592000-15,i*2592000+15,4,0,i*10000+200) for i in range(1000)]
        values[80]=(0,3000000,4,0,0)
        convert,fit=calibrate(values)
        self.assertEqual(convert(259200000),100020000)
        self.assertEqual(fit["anchors"],999)
        self.assertEqual(fit["mhz"],2592.)
        with self.assertRaises(ValueError):calibrate(values[:10])
        values[80]=(2592000,2592010,4,0,800000)
        with self.assertRaises(ValueError):calibrate(values)

    def test_physical_read_accounting(self):
        columns="mono_ns device probe_ns syscr rchar read_bytes write_bytes majflt minflt cpu_ns queue_ns voluntary involuntary sectors busy_ms"
        r={key:0 for key in columns.split()}
        other=dict(r,mono_ns=1000000000,syscr=3,rchar=2097152,sectors=1024)
        stats=host_summary([r,other])
        self.assertEqual(stats["logical_read_mib"],2.)
        self.assertEqual(stats["charged_reads_mib"],0.)
        self.assertEqual(stats["device_read_mib"],.5)
        with self.assertRaises(ValueError):host_summary([r,dict(other,read_bytes=-1)])

from wait_report import classify
from replay_report import compare as reconstruction
from waits import kind

class WaitTests(unittest.TestCase):
    def test_wine(self):
        self.assertEqual(kind(b"16 0xa 0xc0284e82".split()),"ntsync_any")
        self.assertEqual(kind(b"16 0xa 0xc0284e83".split()),"ntsync_all")
        self.assertEqual(kind(b"16 0xa 0xc0287777".split()),"ioctl")
        self.assertEqual(kind([b"running"]),"run")

    def test_bracket(self):
        observations=[(x*1000000,123,1,7,"wine","wait") for x in [0,1,2,7,8]]
        observations.append((9000000,300000,1,9,"wine","wait"))
        x=classify(observations)
        self.assertEqual((x["switches"],x["observed_ms"],x["unchanged_ms"]),(2,9.,3.))
        with self.assertRaises(ValueError):classify(observations[::-1])

    def test_separate_static_motion(self):
        def row(n,pixels,error):
            r=dict(area="lower",kind="stable",clip=n,pixels=pixels)
            for k in ("trail","abs","temporal"):
                r["base_"+k]=1.
                r["test_"+k]=error
            return r
        samples=[row(1,10,.5),row(2,3,1.),row(4,1,0.)]
        self.assertEqual(reconstruction(samples,"lower","stable",False)["abs_pct"],-25.)
        self.assertEqual(reconstruction(samples,"lower","stable",True)["abs_pct"],-50.)
        self.assertIsNone(reconstruction(samples,"upper","stable",True))

class WorkerSamples(unittest.TestCase):
    def test_sweep_coverage(self):
        # Exclude an out-of-window interval and both partial 50 ms bins.
        from spin_report import join
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as folder:
            p=Path(folder)
            (p/"summary.csv").write_text("start,stop,frames\n0,112000000,4\n")
            (p/"frames.csv").write_text("mono_ns,dt_ms\n6000000,7\n49000000,7\n"
                                        "50000000,1\n99000000,7\n100000000,1\n")
            self.assertEqual(list(join(p,{1:5},{1},1,2)),[(1.,5,True),(7.,5,True)])

    def test_pause_count_excludes_return(self):
        from spin_report import aggregate
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as folder:
            p=Path(folder)
            (p/"tasks.csv").write_text("id,samples,first_ns,last_ns,invalid,nonuser,throttled,lost,other_id,retrograde\n"
                                        "1,3,10,20,0,0,0,0,0,0\n")
            (p/"modules.csv").write_text("id,module,samples\n1,game,2\n1,other,1\n")
            (p/"hot.csv").write_text("id,bin_50ms,game_rva_block,samples\n"
                                     f"1,1,{0xa7e5e2},1\n1,1,{0xa7e5e7},1\n")
            self.assertEqual(aggregate(p)[1:],(3,2,{1:1}))
            (p/"modules.csv").write_text("id,module,samples\n1,game,2\n")
            with self.assertRaises(ValueError):
                aggregate(p)

if __name__=="__main__":
    unittest.main()
