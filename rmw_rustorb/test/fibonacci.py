# An action server with rclpy, for the test of actions (test/action.sh):
# /fibonacci of test_msgs/action/Fibonacci, which gives the sequence so
# far as feedback and the whole of it as the result.

import time

import rclpy
from rclpy.action import ActionServer
from rclpy.executors import ExternalShutdownException
from rclpy.node import Node
from test_msgs.action import Fibonacci


class Server(Node):

    def __init__(self):
        super().__init__('fibonacci_server')
        self.server = ActionServer(self, Fibonacci, 'fibonacci', self.execute)

    def execute(self, goal):
        sequence = [0, 1]
        for i in range(1, goal.request.order):
            sequence.append(sequence[i] + sequence[i - 1])
            feedback = Fibonacci.Feedback()
            feedback.sequence = sequence
            goal.publish_feedback(feedback)
            time.sleep(0.02)
        goal.succeed()
        result = Fibonacci.Result()
        result.sequence = sequence
        return result


def main():
    rclpy.init()
    try:
        rclpy.spin(Server())
    except (KeyboardInterrupt, ExternalShutdownException):
        pass


if __name__ == '__main__':
    main()
