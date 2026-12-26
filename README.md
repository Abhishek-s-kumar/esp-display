ESP32 Desk Buddy

ESP32 Desk Buddy is a small interactive desktop robot made using an ESP32 and a 128x64 OLED display.

It displays animated eyes and changes its expressions based on touch input or commands from a web dashboard. It can also show the time, set alarms, run timers, and remind you to take breaks.

Features
Animated robot eyes with smooth movements and blinking.
10 different facial expressions.
Touch-based interaction.
Automatic mood changing.
Sleep mode when there is no activity.
Digital clock using internet time.
Countdown timer.
Alarm setting.
Reminders to drink water, stretch, and stand up.
Web dashboard to control the robot using a phone or computer.
OLED display inversion.
Components Required
ESP32 development board
128x64 SSD1306 OLED display
Jumper wires
USB cable
Touch input using a jumper wire connected to GPIO 4
Circuit Connections
OLED Display
OLED Pin	ESP32 Pin
VCC	3.3V
GND	GND
SDA	GPIO 17
SCL	GPIO 18
Touch Input
Connection	ESP32 Pin
Touch input	GPIO 4

Note: The touchRead() function requires an ESP32 board with supported touch hardware. Check that GPIO 4 supports touch sensing on your board.

Required Libraries

Install these libraries from the Arduino IDE Library Manager:

Adafruit GFX Library
Adafruit SSD1306

The WiFi, WebServer, Wire, SPI, and time libraries are included with the ESP32 Arduino board package.

How to Set Up
Install the Arduino IDE.
Install the ESP32 board package.
Install the required libraries.
Connect the OLED display and touch input to the ESP32.
Open the project code in Arduino IDE.
Update your Wi-Fi details in the code.
cpp
const char* WIFI_SSID = "YOUR_WIFI_NAME";
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";

Select your ESP32 board and the correct COM port.
Upload the code.
Open the Serial Monitor and set the baud rate to 115200.

After connecting to Wi-Fi, the ESP32 will display its IP address in the Serial Monitor.

Open that IP address in a browser connected to the same Wi-Fi network to access the dashboard.

Available Expressions

The robot has 10 different expressions:

Expression	Description
Neutral	Normal eye expression
Happy	Happy-looking eyes
Sleepy	Half-closed eyes
Surprised	Wide-open eyes
Angry	Angry-looking eyes
Sad	Sad expression
Love	Heart-shaped eyes
Dizzy	Circular eyes
Wink	One eye closed
Sus	Suspicious-looking eyes
Touch Controls

The robot responds to different touch actions.

Action	Response
Single tap	Happy expression
Double tap	Happy expression
Three rapid taps	Angry expression
Hold for 1.5 seconds	Sleepy expression
Touch while sleeping	Wakes up the robot
Web Dashboard

The project includes a simple web dashboard that can be opened from a phone or computer.

From the dashboard, you can:

Change the robot's expression.
Start a countdown timer.
Set an alarm.
Stop the timer and alarm.
Turn automatic mood changing on or off.
Enable or disable reminders.
Invert the OLED display.
Check the current mood.
View touch sensor readings.
Clock and Reminders

The robot gets the current time from an NTP server through Wi-Fi.

The clock uses Indian Standard Time (IST).

The clock appears every 3 minutes and stays on the display for 5 seconds.

The project also includes three reminders:

Reminder	Interval
Drink water	45 minutes
Stretch	60 minutes
Stand up	30 minutes

You can turn reminders on or off from the web dashboard.

Sleep Mode

When the robot is not used for 5 minutes, it automatically enters sleep mode.

In sleep mode:

The eyes become sleepy.
A short yawn animation plays.
Small Z characters appear on the display.
Touching the sensor wakes the robot.
Serial Monitor Commands

You can also control the robot using the Serial Monitor.

Command	Action
n	Neutral
h	Happy
s	Sleepy
u	Surprised
a	Angry
m	Change to next expression
A	Turn automatic mood changing on/off
c	Show clock
i	Invert display
I	Normal display
t	Check touch sensor readings
r	Recalibrate touch sensor

Set the Serial Monitor baud rate to 115200.

Troubleshooting

OLED display is not working

Check the SDA and SCL connections.
Make sure the display address is 0x3C.
Check the power connections.

Wi-Fi is not connecting

Check your Wi-Fi name and password.
Make sure the ESP32 is within Wi-Fi range.

Touch sensor is not working

Check whether your ESP32 supports touch sensing on GPIO 4.
Use the t command to check sensor readings.
Use the r command to recalibrate the sensor.

Clock is not showing

Check your Wi-Fi connection.
Make sure the ESP32 has received the time from the NTP server.
Project Structure
text
ESP32-Desk-Buddy/
│
├── DeskBuddy.ino
├── README.md
│
└── images/
    ├── desk-buddy.jpg
    ├── web-dashboard.png
    └── circuit-diagram.png

Technologies Used
ESP32
Arduino C++
OLED Display
I2C Communication
Wi-Fi
HTTP Web Server
NTP Time Synchronization
Future Improvements
Add sound effects.
Add more expressions and animations.
Add custom reminders.
Add an RTC module.
Improve the web dashboard.
Save settings even after restarting the ESP32.
About the Project

This project was made to create a small desktop companion that feels more interactive than a normal digital clock.

The aim was to combine simple animations, touch interaction, and useful everyday features into one small ESP32-based device.

Inspired by the expressive eyes of Anki Vector.
