# main.py -- put your code here!
from esp32 import Partition
import wifi

from system.scheduler import scheduler
from system.hexpansion.app import HexpansionManagerApp
from system.patterndisplay.app import PatternDisplay
from system.backleds.app import BackLEDManager
from system.notification.app import NotificationService
from system.espnow import espnow_service
from system.launcher.app import Launcher
from system.power.handler import PowerEventHandler
from system.power.app import PowerManager
from system.ntpsync.app import NTPSync
from settings import get
from egpio import ePin
from frontboards.utils import detect_frontboard
from tildagonos import tildagonos
import frontboard2026

fb = detect_frontboard()

print(hex(fb))

# Start front-board interface
if (fb & 0xFF00) == 0x2600:
    from frontboards.twentysix import TwentyTwentySix

    frontboard2026.init(fb)
    scheduler.start_app(TwentyTwentySix())
    print("entering 2026")
else:
    from frontboards.twentyfour import TwentyTwentyFour

    scheduler.start_app(TwentyTwentyFour())
    print("entering 2024")

# don't run in safe mode
if ePin((2, 6)).value():
    # Start expansion interface
    scheduler.start_app(HexpansionManagerApp())

    # Start the spinning-tilde boop animation
    if get("enable_boot_animation", default=True):
        from system.boopscreen.app import BoopSpinner

        scheduler.start_app(BoopSpinner(), always_on_top=True)

    # Start led pattern displayer app
    scheduler.start_app(PatternDisplay())

    # Start back led manager
    scheduler.start_app(BackLEDManager())

    # tell tildagonos that we're not in safe mode
    tildagonos.set_safe_mode(False)

# Start root app
scheduler.start_app(Launcher(), foreground=True)

# Start notification handler
scheduler.start_app(NotificationService(), always_on_top=True)

# Start power management app
scheduler.start_app(PowerManager())

# Start NTP time-sync service (sets the RTC from NTP once WiFi connects)
scheduler.start_app(NTPSync())

# Start ESP-NOW background service
scheduler.start_app(espnow_service)

try:
    wifi.connect()
except Exception:
    pass

PowerEventHandler.RegisterDefaultCallbacks(PowerEventHandler)

Partition.mark_app_valid_cancel_rollback()

scheduler.run_forever()
