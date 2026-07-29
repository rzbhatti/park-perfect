/*
The high level logic
If there is no change for about five minutes then turn off both LEDs
if there is a change then
  Blink the GREEN LED if distance is more than 30 at speed proportional to distace
  Turn ON RED LED if the distance is less than 30 
*/
#define distanceThreshold 30
// defines pins numbers
#define trigPin 0
#define echoPin 1
#define ledRed 2
#define ledGreen 3
#define tooFar 500

// defines variables
bool ioState[] = {0,0,0,0,0};
int distanceLast;
long int lastTime;
long int lastBlinkTime;

bool blinkRed;
bool blinkGreen;

void setup() {
  pinMode(trigPin, OUTPUT); // Sets the trigPin as an Output
  pinMode(echoPin, INPUT); // Sets the echoPin as an Input
  pinMode(ledRed, OUTPUT); // Sets the trigPin as an Output
  pinMode(ledGreen, OUTPUT); // Sets the trigPin as an Output
}
void loop() {
  int distanceNow;
  
  distanceNow = getMedianAverageDistance();

  if ((abs(distanceLast - distanceNow) > 1) && (distanceNow < tooFar)){
      if (distanceNow > distanceThreshold) {
        blinkRed = false;
        blinkGreen = true;
      } else {
        blinkRed = true;
        blinkGreen = false;
      }
    distanceLast = distanceNow;
    lastTime =  millis();
  } 
  else { // Turn off both after 30 Sec of inactivity
    if ((( millis() - lastTime) > (30 * 1000 )) || (distanceNow > tooFar)) {
      blinkRed = false;
      blinkGreen = false;
    }
  }

// blinkLed(ledRed, blinkRed);
digitalWrite(ledRed, blinkRed);
blinkLed(ledGreen, blinkGreen);
delay(10);
}

// Blink LED proportional to the distance, with enable input
void blinkLed(int led, bool en){
  if (en == false){
    digitalWrite(led, LOW);
    ioState[led] = false;
    return;
  }
  int d;
  if (distanceLast > tooFar)
    d = tooFar;
  else
    d = distanceLast;

  if (map(d, 30, tooFar, 50, 1000) < (millis() - lastBlinkTime)){
    // toggle led
    if (ioState[led]){
      digitalWrite(led, LOW);
      ioState[led] = false;
    } else {
      digitalWrite(led, HIGH);
      ioState[led] = true;
    }
    lastBlinkTime = millis();
  }

}

int getMedianAverageDistance(){
  const int N = 16;
  const int drop = 4;
  int distArray[16];
    // Get N Distance observations
    getNumObservations(N, distArray);
    // Sort array
    sort(N, distArray);
    // drop top and bottom items and take average
    return getMedianAverage(N, drop, distArray);
  }

void getNumObservations(int n, int* ptr) {
  for (int i = 0; i < n; i++) {
    long duration= 0;
    // Clears the trigPin
    digitalWrite(trigPin, LOW);
    delayMicroseconds(10);
    // Sets the trigPin on HIGH state for 10 micro seconds
    digitalWrite(trigPin, HIGH);
    delayMicroseconds(10);
    digitalWrite(trigPin, LOW);
    // Reads the echoPin, returns the sound wave travel time in microseconds
    duration = pulseIn(echoPin, HIGH);
    *(ptr + i) = duration * 0.034 / 2;
    }  
}

// Funcation to drop N items from top and the bottom of a sorted array 
// and return the average of the array
int getMedianAverage(int arraySize, int drop, int* ptr){
  int sum = 0;
  for (int i = drop; i < arraySize - drop; i++) {
          sum = sum + *(ptr + i);
    }
    return (sum / (arraySize - (2 * drop)));
}

// Function to sort the numbers using pointers
void sort(int n, int* ptr) {
    int i, j, t;
    // Sort the numbers using pointers
    for (i = 0; i < n; i++) {
        for (j = i + 1; j < n; j++) {
            if (*(ptr + j) < *(ptr + i)) {
                t = *(ptr + i);
                *(ptr + i) = *(ptr + j);
                *(ptr + j) = t;
            }
        }
    }
}

// Swap pointers
void swapInt( int*a, int *b){
     int c = *a;
     *a = *b;
     *b = c;
}

// Function get simple average of the N distance observations 
int getNDistance(int n){
  long duration= 0;
  int distance;
  for (int i = 0; i < n; i++) 
  {
  // Clears the trigPin
  digitalWrite(trigPin, LOW);
  delayMicroseconds(10);
  // Sets the trigPin on HIGH state for 10 micro seconds
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);
  // Reads the echoPin, returns the sound wave travel time in microseconds
  duration = duration + pulseIn(echoPin, HIGH);
  }  
  // Calculating the distance
  distance = duration * 0.034 / (2 * n);
  return distance;
}