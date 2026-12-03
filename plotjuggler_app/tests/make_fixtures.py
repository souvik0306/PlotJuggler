#!/usr/bin/env python3
import pathlib
import os
import rosbag
import rospy
from std_msgs.msg import Float64

root = pathlib.Path(os.environ["PJ_SESSION_TEST_ROOT"]).resolve() / "fixtures"
root.mkdir(exist_ok=True)
with rosbag.Bag(str(root / "session.bag"), "w") as bag:
    for i in range(3):
        stamp = rospy.Time.from_sec(100 + i)
        bag.write("/session/value", Float64(i + 1), stamp)
        bag.write("/session/ignored", Float64(99), stamp)
