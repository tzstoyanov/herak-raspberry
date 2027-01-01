# Remote Sensor

Reads data from remote sensors via [MQTT](../../services/mqtt/README.md).

## Configuration
### Compile time option
Use this flag in your CMake file to enable it:  
```
option(ADD_REMOTE_SENSOR "Remote Sensor" ON)
```
### Configuration parameters in `params.txt` file:
```
REMOTE_SENSOR         <sensor name>:<mqtt topic>:<value key>;<sensor name>:<mqtt topic>:<value key>;...
```
Where:
- `<sensor name>` is the name of the sensor, used in logs and to address the sensor.
- `<mqtt topic>` is the MQTT topic to subscribe to in order to receive sensor updates.
- `<value key>` the JSON key of the data into the MQTT payload, if the payload is in JSON format. This parameter is optional. If `<value key>` is not set the MQTT payload is not parsed as JSON, the entire payload is considered as sensor data.

Example configuration of three remote sensors:
```
REMOTE_SENSOR     sensor1:test/sensors/data:temperature;sensor2:test/health;sensor3:test/sensors/data:pressure
```
 - `sensor1` transmits data on the MQTT topic `test/sensors/data` in JSON format, using the `temperature` key.
 - `sensor2` transmits data on the MQTT topic `test/health`, not using JSON.
 - `sensor3` transmits data on the MQTT topic `test/sensors/data` in JSON format, using the `pressure` key.

## Commands
The commands can be executed using the [commands engine](../../services/commands/README.md). The new configuration is [stored](../../services/cfg_store/README.md) on the flash.
- `add:<name>:<mqtt topic>[:<value key>]` - Add new remote sensor with given `name`. The parameters are in the same format as in [Configuration parameters](#configuration-parameters-in-paramstxt-file)
- `dell[:<name>]` - Delete a remote sensor with given `name`. If `name` is omitted, all sensors are deleted

Example command for adding a new remote sensor. The device has address `192.168.1.1`, listens on HTTP port `8080` and uses MQTT topic `test/dev`  
- Using HTTP: `curl http://192.168.1.1:8080/rsensor?add:test:sensor/status:temperature`  
- Using MQTT: send request to topic `test/dev/command` with content `rsensor?add:test:sensor/status:temperature`.  

## APIs
```
int rsensor_get_index(char *name);
char *rsensor_get_name(int idx);
int rsensor_get_value(int index, float *val);
```