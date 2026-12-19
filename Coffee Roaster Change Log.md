Coffee Roaster Change Log.  
Logs of Prompts sends to Gemini AI.

**Original CoffeeRoaster AI Prompt**

You are an expert embedded systems engineer specializing in ESP8266 microcontrollers, physical automation using servo motors, and asynchronous web servers. Your task is to generate a complete, production-ready Arduino firmware (\`.ino\`) file for a Wi-Fi-enabled Coffee Roasting Machine Automation Engine.

Refer to the  Arduino sketch  I already shared with you for the SourdoughMake,  and the instructions below, create a similar sketch for the Coffee Bean Roasting Machine Automation.

\#\#\# 1\. Hardware Architecture & Pin Mapping  
\*   \*\*Target MCU:\*\* ESP8266 (NodeMCU/Wemos D1 Mini layout).  
\*   \*\*Peripherals:\*\* 4 Servos mapping to existing hardware tactile buttons.  
\*     \*ServoTemperature\` \- assigned to pin D1, a continuous rotation Servo  physically mounted to the rotary encoder on the coffee roasting machine that sets the temperature.  To set the roastingTemperature required by the roastingInstruction, according to the rotationTimeToTemperature ratio of 20 ms per a degree celsius of temperature change , calculate the required rotationTime (miniseconds)  to turn it clockwise(+ve value)  to increase by 1 degree celsius, or anticlockwise(-ve value)  to decrease by 1 degree celsius  starting from the last position of servoTemperature (startup temperature is 230 degree celsius). The minimum temperature (turning to the far anticlockwise) is 150 degree celsius. The maximum temperature (turning to the far clockwise) is 240 degree celsius.  
\*     \*ServoTime\` \- assigned to D2, a continuous rotation Servo physically mounted to the rotary encoder on the coffee roasting machine that sets the time.  As the roastingTime tracking will be done by this program instead of the coffee roasting machine, we only need to setMaximumRoastingTime by turning the servoTime 1500ms to the maximumRotationTime clockwise to set it to maximum 20 minutes each time a roastingInstruction is being processed.   
\*     \*ServoOnOff \- assigned to D5, a position rotation Servo physically mounted to the OnOff Button  on the coffee roasting machine. The coffee machine has a startup default of “Off”. Pressing this button once will turn it on. Pressing it a second time will trigger the 5 minute cool down section, after which the machine will shut down by itself. A "Press" writes \`90°\` (active), delays for 0.2 seconds, and reverts to \`0°\` (resting).  
\*     \*ServoFan\` \- assigned to D6, a position rotation Servo  physically mounted to the Fan Button  on the coffee roasting machine. fanSpeed settings can be one of 1,2 or 3\. 3 is the startup default. Pressing the fan button once cycles to the next higher fanSpeed. e.g.  If the current fan speed is 1, pressing once  will set it to 2, then 3, and  wrap it back to 1\.  To set the required fanSpeed, the servoFan will be pressed the required number of times, calculated from the last fanSpeed. A "Press" writes \`90°\` (active), delays for 0.2 seconds, and reverts to \`0°\` (resting). 

\#\#\# 2\. Third-Party Stack Mitigation & Compilation Standards  
\*   \*\*Include Order Dependency:\*\* Core includes must declare first: \`\<Arduino.h\>\`, \`\<ESP8266WiFi.h\>\`, \`\<EEPROM.h\>\`, and \`\<Servo.h\>\`.  
\*   \*\*Legacy Library Overrides:\*\* Explicitly define unsigned/signed aliases (\`u8\_t\`, \`u16\_t\`, \`u32\_t\`, \`s32\_t\`) globally to protect against core framework compilation breaks.  
\*   \*\*Compiler Warning Suppressions:\*\* Wrap \`\#include \<ESPAsyncTCP.h\>\` and \`\#include \<ESPAsyncWebServer.h\>\` using GCC diagnostic pragmas to ignore \`-Wunused-parameter\` alerts natively stemming from the underlying stack.

\#\#\# 3\. Architecture & Functional Parameters  
\*   \*\*Simulation / Test Flag:\*\* Introduce \`const bool testRun\`. When \`true\`, time scaling steps down so \`1 minute \= 1 second\` for rapid integration debugging. When \`false\`, structural clock cycles process at a real \`1 minute \= 60000ms\` scale.  
\*   \*\*Engine States:\*\* Implement an operational state machine using an enum: \`WIFI\_CONFIG\_AP\`, \`MENU\_SELECTION\`, \`Roasting\`, \`Cooldown\`, “Done”.  
\*   \*\*Time Parameters:\*\* Configurable time blocks: Knead (minutes), Degas (minutes), HotProof (hours, float value), Proof (hours, float value), and Bake (minutes). Calculate and track total dynamic time remaining.

\#\#\# 4\. Robust EEPROM Memory to store the Roasting Profile.

\#\#\# 5\. Multi-Mode Wi-Fi Infrastructure & Exclusive IP Session Lock  
\*   \*\*Operation Modes:\*\* Managed via an enum (\`MODE\_NONE\`, \`MODE\_STANDALONE\`, \`MODE\_WIFI\`).  
    \*   \`MODE\_STANDALONE\`: Initializes a localized Soft-AP access point broadcasting its SSID publicly. The SSID must be dynamically computed as \`"SourDough"\` concatenated with the last six hexadecimal digits of the ESP8266 chip's unique ID/MAC address (e.g., \`WiFi.macAddress()\` parsed or \`ESP.getChipId()\`). The access point security key is statically defined as \`"12376254"\`.  
    \*   \`MODE\_WIFI\`: Boots in Station mode (\`WIFI\_STA\`) to connect to network credentials loaded out of EEPROM with a strict 60-second connection timeout threshold. If a timeout occurs, the system resets its structural mode back to \`MODE\_NONE\` and reboots into a Captive Setup state.  
\*   \*\*Exclusive Session Guard:\*\* Implement an IP security gate. The very first IP address that queries the index page (\`/\`) during a session locks the endpoint (\`allowedClientIP\`). Any secondary distinct IP addresses attempting network requests during active operations receive an HTTP \`403 Access Denied\` block.

\#\#\# 6\. Dynamic Asynchronous Web Control Center (Port 80\)  
\*   \*\*Captive Mode Web Page:\*\* If the engine state is \`WIFI\_CONFIG\_AP\`, render a standalone network onboarding portal with entry forms targeting SSID, Password, and target Operation Mode selection. Saves to EEPROM and restarts.  
\*   \*\*Production Controls Web Page:\*\* If connected, present a responsive CSS dashboard that automatically polls/refreshes the system state every 3 seconds via native Javascript.  
**\*   The menu selection process:**  
**\*  Display heading “Coffee Bean Roaster”.**  
**Followed by the  total time in mm:ss format (mm minute, ss=second) of the Roasting dynamically updated as calculated from  the list of roasting instructions, or the remainingTime once Roasting has started. Followed below \+ a 1 character spinning indicator that changes every few seconds when the roasting process starts.**  
**:\* Provide HTML Multiline input box for input of a coffee bean Roasting profile and perform input syntax validation with the following rule:**  
**The first line is the beanName of max 50 characters (truncated to 50 if length of beanName \> 50).**  
**Followed by maximum 10 lines of roastingInstructions in this format : “ mm:ss aaaC bF” where:**   
**“mm:ss” is the roastingTime in minutes and seconds.**

**“aaa” is the 3 digit roastingTemperature in degree celsius (e.g.hat defines the Coffee**   
**“C” is the constant character following the temperature**  
**“b” is the fanSpeed.**  
**“F” is the constant character following the Fan speed.**  
**“b” and “F” are optional, if omitted the Fan speed of 3 is assumed.**  
**E.g. “6:00 180C 3F”  means Roast at 180 degree celsius for 6 minutes with fan speed of 3\.**

**Refer to this  example for a valid coffee roasting profile:**  
**Columbia Paradise92 Geisha Washed.**  
**5:00 170C 2F**  
**4:00 200C**   
**3:00 210C 1F**  
**Note that the fan speed parameter is not used on the second line “4:00 200C”, so  3 will be assumed for the fan speed.**  
**roasting time, temperature and Fan speed  dropdown menus for color choices** 

* **Once a user inputs the roasting profile and clicks the “Roast” button,  the system will validate it, and syntax errors will be highlighted  with the appropriate  error message on the web page.**  
* **If syntax error exists, the input box will be unlocked for the user to edit.**  
* **If there are no syntax errors, the Roasting profile will be reformatted in proper format, e.g. trimming any unwanted lines, or spaces.**   
* **Users can either  click the “confirm” button to start the Roasting, or click the “Edit” button to edit the Roasting profile further.**   
* **The user can click the reset button to restart the program any time during the menu selection or when the Roasting has started.**  
* **user can click the “erase settings” button to erase all eeprom stored settings including the WIFI mode.**  
* **user can click the switch to WIFI settings to switch to WIFI mode when the user is in the standalone mode, and vice versa.**

    \*   \*Action Controls:\* Provide intuitive paths for \`/run\`, \`/pause\` (resumes ongoing processes cleanly), and \`/reset\` (triggers immediate core hardware reset). Include a dual-confirmation safety button structure for clearing settings (\`/erase\_all\`) and switching runtime modes (\`/switch\_mode\`) to prevent accidental user clicks.

\#\#\# 7\. the Roasting process.

* The roasting profile including the beanName and list of roastingInstructions will be displayed again in the format previously mentioned but locked down.  
* The  **ServoOnOff will be pressed once at the start of the Roasting process.**  
* Each line **of roastingInstruction will be processed in turn and highlighted by “\*”  on the web page followed by the remaining time in mm:ss that changes dynamically as the roastingInstruction is processed.**  
* **To process a roastinginstruction,**   
  * **read the roastingTemperature, roastingTime and fanSpeed from the roastingInstruction.**  
  * **turn the servoTemperature to the  roastingTemperature.**  
  * **turn  the servoTime  to set** setMaximumRoastingTime.  
  * **press the servoFan the number of times required to set the  fanSpeed.**  
  * **start a clock to countdown from the roastingTime while update and display it on the web page at the end of the line of roastingInstruction being processed.**  
  * **Also update and display the remainingTime on the heading**  
  * **When roastingTime times up, process the next roastingInstruction from the roastingProfile.**  
* **Once all the roastingInstructon has been processed, ServoOnOff will be pressed once, the message “Roasting Done. Cooling Down” will be displayed, control pass back** to the menu selection process.

\#\#\# 8\. Strict Logging Architecture & Layout Constraints  
\*   \*\*Debug Sanitization:\*\* Enclose hardware logging profiles into categorical scopes governed by \`DebugLevel\` parameters (\`DebugLevel \>= 1\` and \`DebugLevel \>= 2\`).  
\*   \*\*Duplicate Loop Suppression:\*\* Inside the asynchronous loop sequence, log changes utilizing comparative historical variables (\`lastLoggedState\`, \`lastLoggedStep\`, \`lastLoggedLoop\`). Suppress looping log readouts if indices do not change between clock increments.  
\*   \*\*Initial Boot Sign-Off Guard:\*\* At the very start of the \`if (DebugLevel \>= 1)\` conditional logic inside \`setup()\`, execute a dedicated for-loop block printing \*\*exactly 10 lines\*\* of the terminal separator \`"=================================================="\` out to the \`Serial\` interface before any other diagnostic text profiles print.

**Change Log**

 Release 0.1

1. Change to  Serial.begin(74880);  
2. Change to String apSsid \= "Roaster";   
3. Logs the following:  
- Whether running in testMode or production mode.  
- the WIFI mode being used: standalone or WIFI, the IP address of this device.   
- If in standalone mode, logs the SSID of the STanalone WIFI AP If in WIFI mode,  logs the SSID and this device is attempting to connect to, logs the status of the connection, and any failed connections.  
- logs the IP address of the client connected to this device. 

4. When the input is keyed into The input page, it timeout and refreshes too quickly. The user cannot input anything, nor use the cut and paste function on the iphone to transfer the roasting profile to the input field.  
     
     
    Release 0.2

1. Add current status of  Input, confirm, roasting, paused to the web page before the Total Time.  
2. Remove all codes for the testRun mode.  
3. Logs the roasting time for each line of roasting instruction.  
4. Add the header “mm:ss” to all longs presenting the Total Remaining time.  
5. Change the completion message from “Process Complete” to “Roasting Done. Cooldown 5 minutes”.

   

    Release 1.0 

   

Switching the board from ESP8266 to ESP32-WROOM-32-4Mb. Adjust the code where required including assigning new pins for the Servomotors.  
Fix compilation error: Compilation error: 'RTC\_CNTL\_BROWNOUT\_REG' was not declared in this scope; did you mean 'RTC\_CNTL\_BROWN\_OUT\_REG'?

	 Release 1.1  
		set the register to fix the brownout  error at start up.  
		Fix the reboot problem, by adding an explicit Watchdog yield (vTaskDelay) or standard delay(1) inside the network attachment, ensuring the background tasks are fed, and wrapping the code updates safely.  
Here is the updated initialization block. Update your setup() function and the top of your sketch with these adjustments:

	 Release 1.2  
the duration in second has been incorrectly calculated as minutes by statements simular to this. please fix all such occurrences.  
animate the spinner directly in the browser's frontend using simple HTML/CSS or JavaScript. This takes the processing load entirely off your ESP32's state machine loop.

when cool down is complete. display the message "Cooldown complete. Press restart to roast again. Change the name of the reset button on the web page to Restart.

 Release 1.3

1. remove all “mm:ss” prefixes before the actual time display on web page.  
2. While Roasting is in progress, allow users to change the Roast time, Temperature and Fan speed on any Roasting instructions except the instructions already processed. Then dynamically adjust the temperature, fan speed and the remaining time for this step, and the remaining time for the entire roasting process. Refreshes these on the web page. Locks down the steps already completed.

 Release 1.4

1. Add a release number such that everyone you modified the code, the comment release number will be incremented. Start with release 1.4 in this version.  
2. The Standalone AP wifi SSID shows Roaster000000 i, 000000 should be replaced with the last 6 hexadecimal digits of the MAC address of the ESP.   
3. Remove the single client protection. Allow all clients to connect.  
4. After roasting is done, and cooldown started, store the final roasting profile to EEProm including the changes by the users during the Roasting process.  
   

 Release 1.5

1. The SSID is still Roaster000000.  
2. All the Logs are gone. please restore all the logs with the remaining time hh:ss as headier.  
3. Add Release number to the title of the Web page e.g. “Coffee Roaster 1.5”.

Release 1.6

1. The SSID MAC Address problem is still there still showing as "Roaster000000" not the MAC address.

Release 1.7

1. Put back release number as comment on the top of the sketch starting with release 1.7 

and reflect that on the title of web page “Coffee Roaster 1.7

2. The SSID MAC Address problem is still unresolve, SSID of the standalone AP still showing as "Roaster000000" not the MAC address.

Release 1.8 \- AI completely lost memory and mix this project up with the SourDough, and replaced all core coffee roaster machine with that from the  Sourdough machine. I have to restore the  back coffee machine code from GTI hub and restart from there.

Base on the attached code, adjust the following:

1. Add a const to store the release number such that everyone you modified the code, the release number will be incremented. Start with release 1.8  in this version. Update this release number every time I ask you to modify the code.  
2.   
3. Change the title of the web page from “Coffee Bean Roaster” to “Coffee Roaster 1.8” where 1.8 is the release number.  
4.   
5. Remove all “mm:ss” prefixes before the actual time display on web page.  
6.   
7. Add back the “mm:ss” header to the log messages.

8. While Roasting is in progress, allow users to change the Roast time, Temperature and Fan speed on any Roasting instructions except the instructions already processed. Then dynamically adjust the temperature, fan speed and the remaining time for this step, and the remaining time for the entire roasting process. Refreshes these on the web page. Locks down the steps already completed.  
9.   
10. After roasting is done, and cooldown started, store the final roasting profile to EEProm including the changes by the users during the Roasting process.  
11.   
12. Change the standalone WIFI AP password to “98729981”.  
13.   
14. Remove the single client protection. Allow all clients to connect.  
15.   
16. The SSID of standalone WIFII AP is incorrectly formatted as Roaster000000 instead of Roaster followed by last six digits of the MAC address, The reason `WiFi.macAddress()` is still returning zeros is due to a known quirk in the ESP32/ESP8266 network stack initialization timing: even after calling `WiFi.mode()`, the high-level wrapper can sometimes fail to query the system registers fast enough before the radio interface fully boots up. To solve this permanently, we can bypass the high-level `WiFi.macAddress()` wrapper entirely and call the native ESP-IDF hardware function **`esp_read_mac()`**. This function pulls the unique factory-burned MAC address directly from the chip's eFuse registers. It works instantly at boot time regardless of the current Wi-Fi state or mode.Additionally, the string assignment inside computeDynamicAPProperties needs to explicitly set the base name to "Roaster" instead of appending to the global string instance, which avoids compound appending bugs.  
17.   
18.   
    

Release 1.20  
\*1.  All logs need mm:ss header added, mm:ss is the remaining time of roasting when roasting has started.  
\*2. When roasting started, on “Active Profile:” display on the page, show “Roasting Profile:”,  instead of showing “Step 1:” show “1:” to simplify the look. Change format of “Time (s)” to mm:ss: and allow mm and ss to be edited as a single field”. Apply standard validation rules for mm:ss.   
\*3. When roasting started, as the web page refreshes too quickly, it’s hard for user to edit each roasting instruction due to frequent timeout.  
\*4. When reset is pressed, the iphone shows “System Resetting” but cannot automatically reconnect to the web page and show the home page. You have to exit and restart the browser to see the home page again. Can we allow an automatic redirect ?

### **Release 1.21:**

1. **AP Password Updated:** Changed the fallback Access Point password to `new one.`  
2. **Dynamic Live Step Updates (Real-Time Actuation):** When modifying a step using the web UI, the code now checks if the edited instruction is the *currently executing* step. If it is, it explicitly compares the new values against the actively working hardware states (`lastTemperature` and `lastFanSpeed`). If a change is detected, it instantly triggers the corresponding servo routines (`adjustTemperature`, `adjustFanSpeed`, and resetting the time servo via `setMaximumRoastingTime`) to apply the modifications immediately mid-roast.

### **Release 1.22:**

\*1 After this log,   
\[03:20\] \[Hardware\] Turning Time Servo Clockwise to Max (20 mins)  
\[03:25\] \[Hardware\] Temp change from 180C to 230C. Diff: 50\. Running servo for 5000 ms  
ESP32 rebooted with this error:  
E (94800) task\_wdt: Task watchdog got triggered. The following tasks/users did not reset the watchdog in time:

### **Release 1.23:**

\*1 Add Roast time validation to the Roasting profile input as well as  the roasting instruction updates while roasting is running- valid time is from 1 second to 20 minutes.

### **Release 1.24:**

\*1 Improved accuracy of the temperature adjustment by first setting to the maximum 240C or the minimum 150C ( whichever is closer to the last temperature)  by extra Servo duration than required. Then adjust accurate time to the target temperature from 240C or 150C. This will avoid a temperature adjustment inaccuracy to be add on to and  drifted from one adjustment to the next.    
\*2 WIFI failed to connect the first time after the WIFI setting was erased. Confirmed this is a hardware/power issue. To connect WIFI for the first time, a more stable power right from the power adaptor is required instead of connecting to the PC’s USB port. After the initial connection, WIFI connects fine even when powered by the USB port of the PC.

### **Release 1.25:**

\*1 Tuned temperature adjustment duration/degree ratio.  
\*2 Use separate Servo pressing angles for FanServo and the OnOffServo and increase the angle to assert larger pressing force. The position and size (1mm larger than the diameter of the actual tic tac switch component hidden behind the plastic film is required need to be accurate. You need to remove the plastic film to find the accurate position of these switches, the drawing on the plastic film my be inaccurate and misguide you.  
\*3 Add a safety measure to adjust temperature to 150C and time to 1min to  ensure the roaster cools down at the end of roasting incase the OnOff presser got loose and fails to press the button.  

### **Release 1.26:**

Modify the  attached sketch of the latest release 1.25 for the Coffee Roaster with the following:  
\*1 I connected a pt100 temperature sensor to the max31865. Assign pins and adds current temperature sensed by pt100 and the target temperature to the Web page on the top after Total Time. 

\*2 Assign pins to add an I2C SSD1306 OLED. Avoid GPIO 21 in pin assignment. Display the Title “Auto Roaster “ & the release number, the WIFI SSID and IP address both in standalone mode and in WIFI mode, the Status, the Total/Remaining time, the target temperature and the temperature sensed by pt100. 

### **Release 1.28:**

Change AP SSID to “Beanxxxxxx”.

### **Release 1.29:**

modify the attached code to restructure the display when Roasting has started to the following:   
Title  
Line Seperator  
Total Time  
Fan speed  
Target Temperature  
Current Temperature  
Step Time

### **Release 1.30:**

Refer to the attached code.   
\*1 Tidy up OLED display during Roasting.  
\*2 do not display current temperature if pt100temp \< \-99 (invalid).

### **Release 1.33:**

Refer to the attached code.   
\*1 Add a push button as kill switch assigned to GPIO 4\.  
Use interrupt for button detection logic..  If the button is pressed when Roasting has started, display “Cool Down?”  on the OLED display. If kill switch is pressed again \- i.e. confirming to cool down, bypassing all remaining Roasting instructions and proceed to cool down immediately (including pressing the OnOff button.

### **Release 1.34:**

Refer to the attached code.   
\*1 Add a “Servo Set up”  button to the web page for input mode, When pressed , clear the OLED display. Display the following Servo Set Up screen with parameters stored in EEPROM to be edited by user. If not found in EEPROM, use  \[default value\]. Followed by a test button for each parameter. If the test button for that parameter is pressed, the specific routine is called to test the servo motor function.   
Servo Set Up screen:  
Title  
Status: Set up  
Line Seperator  
OnOff Angle \[default 50\]  \[test button \- pressing this button will invoke executeServoPress(ServoOnOff,the OnOff value input by user);

Fan Angle \[default 45\]  \[test button \- pressing this button will invoke executeServoPress(ServoFan, value input by user);

Minimum Time Duration  \[default 6000 ms\]    \[test button \- pressing this button will invoke   setRoastingTime(value input by user);

Maximum Time Duration  \[default 1500 ms\]  \[test button \- pressing this button will invoke   setRoastingTime(value input by user);  
Ratio 150C \[default 45 ms\]  \[test button \- pressing this button will invoke adjustTemperature(150, value input by user);   
Ratio 240C \[default 45ms\]  \[test button \- pressing this button will invoke adjustTemperature(240, value input by user);  
Ratio 160C \[default 43 ms\]  Actual Temperature \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(160, if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (160-150)/ (Actual Temperature \- 150), else use value input by user);  
Ratio 170C  \[default 43\] Actual Temperature  \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(170,  if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (170-150)/ (Actual Temperature \- 150), else use value input by user);  
Ratio 180C \[default 43\] Actual Temperature  \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(180,  if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (180-150)/ (Actual Temperature \- 150), else use value input by user);  
Ratio 190C \[default 43\] Actual Temperature \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(190,  if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (190-150)/ (Actual Temperature \- 150), else use value input by user);  
Ratio 240C  \[default 41 ms\]  Actual Temperature \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(200,  if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (240-200)/ (240 \- Actual Temperature), else use value input by user);  
Ratio 210C  \[default 41 ms\]  Actual Temperature \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(\[210,  if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (240-200)/ (240 \- Actual Temperature), else use value input by user);  
Ratio 220C  \[default 41 ms\]  Actual Temperature \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(\[200,  if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (240-220)/ Actual (240 \= Temperature), else use value input by user);  
Ratio 230C  \[default 41 ms\]  Actual Temperature \[displayed as blank to be input\]   \[test button \- pressing this button will invoke adjustTemperature(\[200,  if Actual Temperature has been input by user, calculate the new ratio \= current ratio \* (240-230)/ (240 \- Actual Temperature), else use value input by user);

At the bottom of the web page, add a “Cancel” button and a “Save” button. if Save button is pressed, save the new values to EEPROM and apply new values to the Roasting logics. If cancel button is pressed, ignore the new values, return to the previous screen.

### **Release 1.35:**

Refer to the attached code.   
\*1 When saving the Servo set up parameters to EEPROM, it corrupts the roasting profile saved to EEPROM. This may be a EEPROM address conflict.  To fix it , in the EEPROM, move the Servo set up parameters before the Roasting profile. So Roasting profile can be as long as it can be without corrupting other parameters.  
   
\*2 The OnOff Angle and Fan Angle previously saved becomes corrupted data shown on the servo set  up page. This may not be the same issue as the EEPROM address conflict in \*1. Is it a possible web page to variable conversion issue ?

\*3 Change Ratio 150C and Ratio 240C to the same format as the other Temperatures. e.g. Ratio 160C, Ratio 230C.

\*4 For each Ratio for target temperature, change the logic for Actual Temperature as follows:  add the “Calc” button following the Actual Temperature. When pressed, and if Actual Temperature is not blank. calculate the new Ratio according to this formula:   
 	If target temperature \< 195,  current ratio \* (target Temperature \-150)/ (Actual Temperature \- 150\)  
if target temperature \> 195,  current ratio \* (240-target temperature)/ (240 \- Actual Temperature)  
Display the new Ratio on the Ratio temperature field and blank the Actual Temperature field. When test button is pressed, use the displayed Ratio Temperature value for the adjustTemperature call. Save this value to EEPROM when the Save button is pressed.

\*5 In the Servo set up web page, change the validation rules to allow a maximum 2 decimal places for all the Actual Temperature and Ratio. Keep the input validation for OnOff Angle and Fan Angle  as integers.

\*6 Change the format of the Menu Selection page as follows:  
	Title  
Status  
Total Time:  
Temperature:   
Separator  
…. keep the rest unchanged —--

\*7 Change the format  of the Roasting page as follows:  
	Title  
Status:  
Total Time:  
Target: (display target temperature in the roasting step)  
Current:  (display current temperature from pt100 with 2 decimal places)  
RoR: aa[.](http://nn.nn)bb  C/min (where aa.bb is the Rate of Rise(2 decimal places) – a term in Coffee Roasting that measures the temperature change per minute).  
Separator  
…. keep the rest unchanged —--

\*8 Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

\*9 Refer to the attached code to fix the following problems: \*1 RoR could not be updated and stays at 0.00 C/min all the time. \*2 OnOff Angle and Fan Angle could not be saved and restored properly. e.g. OnOff Angle was input as 50 but restored from EEPROM and displayed as 2949170\. Fan Angle was input as 45 but restored and displayed as 393216045\. 

This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Do not produce the entire code.   
Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages.

Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

\*10 Refer to the attached code. Change the format of the OLED screen as follows:

On the OLED start up screen, add the following after the separator:  
Title  
Seperator  
Status: :  
Time :  
Current Temperature  “C” (no subheading)  	RoR: current RoR “C/min”  
SSID :   
IP : 

This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Do not produce the entire code.   
Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages. Only produce an explanation of changes and code snippets for modified sections, not entire list of codes.

### **Release 1.36:**

Refer to the attached code. This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages.   
Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

\*1 Add a “Chart” button to the Roasting page. When this button is pressed, a new Chart page is displayed as follows:  
Title  
Status:  
Remaining Time:  
Target Temperature  
Current Temperature  
RoR  
Separator  
Roasting Chart  
Seperator

Plot A line chart using native pure HTML5 Canvas /SVG. Do not call any external java scripts:   
X\*\*  time (cumulated starting from 00:00  when the roasting starts)   heading “Time”, tick marks and scale every minute in mm:ss format , e.g. 1:00 2:00 for 1 minute and 2 minute.

the following values collected every 10 seconds as Y:  
Y1\*\* target temperature from roasting instruction (brown) , heading “Target C”, , tick marks and scale in brown  every 50 C, e.g. \-50C, 0C, 50C, 100C, 150C, 200C, 250C, 300C.

Y2\*\* current temp from pt100 (red) , heading “Stove C, no need to add extra tick marks/scale, as they are the same as Y1.  
Y3\*\* RoR (blue), heading “RoR C/min”, tick marks and scale in blue every 10 units, e.g. \-30,-20,-10,0,10,20,...,100

Auto refresh the chart every 10 seconds.

Create a temporary .CSV file to store the collected values X,  Y1, Y2 and Y3 in the ESP32 Flash memory of ESP32.

\*2 at the bottom of the Chart page, Add a “Return” button. If pressed, go back to the Roasting page.  
   
\*3 Add a button to allow this file to be downloaded to the user’s device via the web server.  
Erase the temporary file when Roasting is confirmed to start.

\*4 The calculateRoR() function calculates the RoR for coffee roasting. But it takes samples every 60 seconds. Modify it such that it takes samples every 10 seconds and keeps a rolling history of the samples from the last minute. Then calculate the RoR based on the sample from 60 seconds ago.

**Release 1.37:**

Refer to the attached code. This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages. 

Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

\*1 set up a const ServoMode \= false. When ServoMode \== true, follow current codes to drive the coffee roasting machine using Servos. When ServoMode \== false, use the following new logics to drive the coffee roasting machine using digital I/O pins directly:

Reuse the existing pins already assigned to the Servos as the digital I/O pins.

const int TemperaturePin \= 16;

const int TimePin        \= 17;

const int OnOffPin       \= 18;

const int FanPin         \= 19;

Add two more pins 

const int TemperatureAPin \= 25; // GPIO assigned for Temperature 

const int TimeAPin= 23; // GPIO assigned for Time Quadrature Signal

Set up all six pins above for digital output, initial level High

else follow existing logics to set up these pins for servo.

ExecuteServoPress \- create a new function named ExecuteDigitalPress .

When not ServoMode calls this new function instead of ExecuteServoPress.

output low to the pin 

delay 150ms

output high to the pin

delay 150ms

SetMaximumTime \- When not ServoMode use a different logic:

simulate the signal output of a rotary encoder when someone keeps turning clockwise quickly for 3 seconds using the two pins TimePin (the leading pin when turning encoder clockwise) and TimeAPin (lagging pin when turning encoder clockwise)  

SetMinimumTime \- When not ServoMode use  different the logic:

simulate the signal output of a rotary encoder when someone keeps turning anticlockwise quickly for 3 seconds using the two pins TimePin (the lagging pin when turning encoder anticlockwise) and TimeAPin (leading pin when turning encoder anticlockwise)  

AdjustTemperature \- create a new function named AdjustTemperatureDigital.

When not ServoMode calls this new function instead of AdjustTemperature.

Keeps the current logics to set default last temperature as 230

diff \= targetTemperature \- lastTemperature.

if diff \> 0

	Repeat the following the number of times \== abs(diff):

simulate the signal output of a rotary encoder when someone turns the rotary encoder clockwise to create one cycle of wave output where TemperaturePin is the leading pin, TemperatureAPin is the lagging pin when someone turns the rotary encoder clockwise. 

if diff \< 0

	Repeat the following the number of times \== abs(diff):

simulate the signal output of a rotary encoder when someone turns the rotary encoder anticlockwise to create one cycle of wave output where TemperaturePin is the lagging pin, TemperatureAPin is the leading pin when someone turns the rotary encoder anticlockwise. 

if diff \== 0 no need to output anything

For all cases, set lasTemperature \= targetTemperature

If ServoMode \== true,display the Servo Set up button and keep current Servo set up codes.

If ServoMode \== false, display the Interface Test button instead of the servo set up button. Create a digital set page similar to the Servo set up page with the following:

Interface Test screen:

Billy Sourdough \[release and version\]

Interface Test

Line Seperator

OnOff  \[test button \- pressing this button push the Onoff pin once.

Fan   \[test button \- pressing this button push the Fan pin once.

	Minimum Time \-   \[test button \- pressing this button will invoke   setMinimumTime once.

	Maximum Time \-   \[test button \- pressing this button will invoke   setMaximumTime once.

	150C  \[test button \- pressing this button will invoke adjustTemperature(150);

	160C  \[test button \- pressing this button will invoke adjustTemperature(160);

	repeat this to the other temperatures 10 degrees apart until l 240C.

At the bottom of the web page, add a “Return” button If retyrb button is pressed return to the previous screen.

**Release 1.38:**

Refer to the attached code. This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages. 

Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

\*1 There is already a hardware kill switch. Add a Cooldown button on the Roasting page (on the line after the pause button).  
to be displayed when status is running. When pressed, display the “Confirm to Cooldown” button. When pressed, following similar logic as the hardware kill switch to immediately go to cooldown stage skipping the rest of the roasting instructions.

\*2 On the iphone browser, when a button is clicked that requires a reboot of the ESP32 (e.g. Reset, Save Config, Switch to WIFI/Standalone, Erase Config , the browser cannot get back the page after the reboot. To fix this, display the countdown message while the ESP32 reboots, then reconnect to the page.

**Release 1.38a:**

Refer to the attached code. This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages. 

Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

The String generateRebootingHtml function did not work as expected, the browser still hung after ESP32 rebooted.  
Please check what else can be the problem. See if removing Authorized client security check will be better.

**Release 1.39:**

Refer to the attached code. This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages. 

Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

**\*1 Modify the** void updateOledDisplay() to display the following 

if the current state is Roasting,  do not display the SSID and IP address, keep the current status , total time, and the temperature and RoR.

Add the current instructions and the next 3 instructions to be executed, each on its own line, roll it up as each instruction is completed, with the following format.

n/m mm:ss tttC FAN f

where   
n is the current instruction number  
m is the total number of instructions.  
mm:ss is the time from the current roasting instruction in minutes seconds format.  
ttt is the target Temperature  
f is the target fanspeed

**Release 1.40:**

Refer to the attached code. This is the ESP32 Coffee Roasting Automation project. Please do not include any ESP8266 codes. Keep all previously defined log messages intact, do not try to streamline the code by removing any of the serial.print statements and debug messages. 

Produce the fully updated source code, followed by an explanation of changes and code snippets for modified sections.

\*1 Instead of using .CSV file format for the roasting log, use the excel file format instead. Also change the format for time from seconds to mm:ss where mm is minute, ss is seconds.  
