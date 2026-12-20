"""One NVML sample. Initialization and shutdown run outside measured windows."""
import ctypes as c
from time import monotonic_ns

class Sampler:
    def __init__(self):
        self.nv = c.CDLL("libnvidia-ml.so.1")
        self.device = c.c_void_p()

    def call(self, name, *args):
        status = getattr(self.nv, "nvml" + name)(*args)
        if status:
            raise RuntimeError(f"{name} returned NVML status {status}")

    def value(self, name, *args):
        result = c.c_uint()
        self.call(name, self.device, *args, c.byref(result))
        return result.value

    def __enter__(self):
        self.call("Init_v2")
        try:
            self.call("DeviceGetHandleByIndex_v2", 0, c.byref(self.device))
        except BaseException:
            self.call("Shutdown")
            raise
        return self

    def __exit__(self, *exc):
        self.call("Shutdown")

    def read(self):
        util = (c.c_uint * 2)()
        memory = (c.c_ulonglong * 3)()
        reason = c.c_ulonglong()
        t = monotonic_ns()
        self.call("DeviceGetUtilizationRates", self.device, c.byref(util))
        self.call("DeviceGetMemoryInfo", self.device, c.byref(memory))
        status = self.nv.nvmlDeviceGetCurrentClocksThrottleReasons(self.device, c.byref(reason))
        return dict(mono_ns=t, gpu_pct=util[0], mem_busy_pct=util[1],
                    vram_mib=memory[2] // 2**20, core_mhz=self.value("DeviceGetClockInfo", 0),
                    mem_mhz=self.value("DeviceGetClockInfo", 2),
                    temp_c=self.value("DeviceGetTemperature", 0),
                    power_w=self.value("DeviceGetPowerUsage") / 1000,
                    throttle=reason.value if status==0 else -1, probe_ns=monotonic_ns()-t)
