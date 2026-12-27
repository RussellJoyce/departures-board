/*
 * Departures Board / Matrix Departures Board / Departures Board +
 * (c) 2026 Gadec Software / Russell Joyce
 *
 * swanageDataClient Library
 *
 * https://github.com/gadec-uk
 *
 * This work is licensed under Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International.
 * To view a copy of this license, visit https://creativecommons.org/licenses/by-nc-sa/4.0/
 */

#include <swanageDataClient.h>
#include <JsonListenerGS.h>
#include <WiFiClientSecure.h>
#include <responseCodes.h>
#include <cstring>

#define DEBUG_PRINTING 0
#if DEBUG_PRINTING
#define DEBUG_PRINTF(fmt, ...) Serial.printf(fmt, __VA_ARGS__)
#else
#define DEBUG_PRINTF(fmt, ...) do {} while(0)
#endif

swanageDataClient::swanageDataClient(swanageStation *station, sharedBufferSpace *sharedBuffer) : xStation(station), js(sharedBuffer)
{
    firstDataLoad = true;
}

//
// Function to remove HTML tags from a character array
//
void swanageDataClient::removeHtmlTags(char *input)
{
    bool inTag = false;
    char *output = input; // Output pointer

    for (char *p = input; *p; ++p)
    {
        if (*p == '<')
        {
            inTag = true;
        }
        else if (*p == '>')
        {
            inTag = false;
        }
        else if (!inTag)
        {
            *output++ = *p; // Copy non-tag characters
        }
    }

    *output = '\0';
}

void swanageDataClient::replaceWord(char *input, size_t inputSize, const char *target, const char *replacement)
{
    if (!input || !target || !replacement || inputSize == 0)
    {
        return;
    }

    size_t targetLen = strlen(target);
    if (targetLen == 0)
    {
        return; // Prevents infinite loop on empty target
    }

    size_t replLen = strlen(replacement);
    size_t inputLen = strlen(input);

    // Count target occurrences to compute required memory
    size_t matchCount = 0;
    const char *countPos = strstr(input, target);
    while (countPos)
    {
        matchCount++;
        countPos = strstr(countPos + targetLen, target);
    }

    if (matchCount == 0)
    {
        return; // No work needed
    }

    // Calculate target string length after replacement
    size_t requiredLen = inputLen;
    if (replLen > targetLen)
    {
        requiredLen += matchCount * (replLen - targetLen);
    }
    else
    {
        requiredLen -= matchCount * (targetLen - replLen);
    }

    // Verify final size + null terminator ('\0') fits within allocated memory
    if (requiredLen + 1 > inputSize)
    {
        return; // Would overflow: perform no changes
    }

    // Perform replacements safely in-place
    char *pos = strstr(input, target);
    while (pos)
    {
        size_t tailLen = strlen(pos + targetLen);

        // Shift remaining string including trailing '\0'
        memmove(pos + replLen, pos + targetLen, tailLen + 1);

        // Copy replacement into target position
        memcpy(pos, replacement, replLen);

        // Advance search position past the replacement
        pos = strstr(pos + replLen, target);
    }
}

//
// Fetches the Departure Board data
//
int swanageDataClient::fetchDepartures(rdStation *station, const char *stationId, const char *stationName, bool includeCallingTimes)
{
    unsigned long perfTimer = millis();
    bool bChunked = false;
    js->lastResultMessage[0] = '\0';

    // Reset the counters
    xStation->nextService = 0;
    xStation->numServices = 0;
    addedStopLocation = false;
    numStoppingPoints = 0;
    endCAL = nullptr;
    prevEndCAL = nullptr;
    addCallingTimes = includeCallingTimes;
    strcpy(xStation->location, "");

    for (int i = 0; i < MAXBOARDSERVICES; ++i)
    {
        strcpy(xStation->service[i].serviceID, "");
        strcpy(xStation->service[i].sTime, "");
        strcpy(xStation->service[i].serviceType, "");
        strcpy(xStation->service[i].serviceOperator, "");
        strcpy(xStation->service[i].direction, "");
        strcpy(xStation->service[i].origin, "");
        strcpy(xStation->service[i].destination, "");
        strcpy(xStation->service[i].calling, "");
        strcpy(xStation->service[i].sortTime, "");
        xStation->service[i].specialService = false;
        xStation->service[i].sortOrder = 0;
    }
    id = 0;
    stcp[0] = '\0';

    struct tm now;
    getLocalTime(&now);
    char currentDate[11];
    sprintf(currentDate, "%04d/%02d/%02d", now.tm_year + 1900, now.tm_mon + 1, now.tm_mday);
    char currentTime[6];
    sprintf(currentTime, "%02d:%02d", now.tm_hour, now.tm_min);

    WiFiClientSecure httpsClient;
    httpsClient.setInsecure();
    httpsClient.setTimeout(8000);
    httpsClient.setConnectionTimeout(8000);

    int retryCounter = 0; // retry counter
    while ((!httpsClient.connect(apiHost, 443)) && (retryCounter < 10))
    {
        delay(100);
        retryCounter++;
    }
    if (retryCounter >= 10)
    {
        strcpy(js->lastResultMessage, "Error: Connect timed out");
        return UPD_NO_RESPONSE;
    }

    DEBUG_PRINTF("Fetching data from https://%s%s%s/%s.json\n", apiHost, timetableApi, currentDate, stationId);

    int reqRows = MAXBOARDSERVICES;
    String data = "GET " + String(timetableApi) + String(currentDate) + "/" + String(stationId) + ".json";
    data += (" HTTP/1.0\r\nHost: ") + String(apiHost) + "\r\nConnection: close\r\n\r\n";
    httpsClient.print(data);
    retryCounter = 0;
    while (!httpsClient.available())
    {
        delay(100);
        retryCounter++;
        if (retryCounter >= 80)
        {
            httpsClient.stop();
            strcpy(js->lastResultMessage, "Error: GET timed out");
            return UPD_TIMEOUT; // No response within 8s
        }
    }
    unsigned long dataSendTimeout = millis() + 1000UL;
    while ((httpsClient.available() || httpsClient.connected()) && (millis() < dataSendTimeout))
    {
        String line = httpsClient.readStringUntil('\n');
        // check for success code...
        if (line.startsWith("HTTP"))
        {
            if (line.indexOf("200 OK") == -1)
            {
                httpsClient.stop();
                strlcpy(js->lastResultMessage, line.c_str(), sizeof(js->lastResultMessage));
                if (line.indexOf("401") > 0)
                {
                    return UPD_UNAUTHORISED;
                }
                else if (line.indexOf("500") > 0)
                {
                    return UPD_DATA_ERROR;
                }
                else if (line.indexOf("404") > 0)
                {
                    // Treat 404 as no services for this station/date
                    strlcpy(xStation->location, stationName, sizeof(xStation->location));
                    return UPD_SUCCESS;
                }
                else
                {
                    return UPD_HTTP_ERROR;
                }
            }
        }
        else if (line.startsWith("Transfer-Encoding:") && line.indexOf("chunked") >= 0)
            bChunked = true;
        if (line == "\r")
        {
            // Headers received
            break;
        }
        delay(1);
    }
    JsonStreamingParserGS parser;
    parser.setListener(this);
    parser.reset();
    fetchingDepartures = true;
    long dataReceived = 0;
    keepRoute = false;

    char c;
    dataSendTimeout = millis() + 12000UL;
    perfTimer = millis(); // Reset the data load timer
    while ((httpsClient.available() || httpsClient.connected()) && (millis() < dataSendTimeout))
    {
        while (httpsClient.available())
        {
            c = httpsClient.read();
            parser.parse(c);
            dataReceived++;
        }
        delay(5);
    }

    httpsClient.stop();
    if (millis() >= dataSendTimeout)
    {
        sprintf(js->lastResultMessage, "Error: Timeout after %d bytes", dataReceived);
        return UPD_TIMEOUT;
    }

    if (!xStation->location[0])
    {
        // We didn't get a location back so probably failed
        strcpy(js->lastResultMessage, "Error: Incomplete data (no location)");
        return UPD_DATA_ERROR;
    }

    // Get the sort times (scheduled or estimated if present)
    for (int i = 0; i < xStation->numServices; ++i)
    {
        strcpy(xStation->service[i].sortTime, xStation->service[i].sTime);
    }

    // Filter out any services that have already departed
    for (int i = 0; i < xStation->numServices; ++i)
    {
        xStation->service[i].sortOrder = i;
        if (timeDiff(xStation->service[i].sortTime, currentTime) < 0)
        {
            xStation->nextService = i + 1;
            DEBUG_PRINTF("Skipping service %d at %s as it departed before %s\n", i, xStation->service[i].sortTime, currentTime);
        }
        else
        {
            DEBUG_PRINTF("Not skipping service %d at %s as it departs after %s\n", i, xStation->service[i].sortTime, currentTime);
        }
    }

    if (strlen(xStation->service[xStation->nextService].calling) + 1 < MAXCALLINGSIZE)
        strcat(xStation->service[xStation->nextService].calling, ".");

    sanitiseData();

    bool noUpdate = true;
    bool secondaryChange = true;
    if (!firstDataLoad)
    {
        // Check for any changes
        if (station->numServices != xStation->numServices || strcmp(station->location, xStation->location))
        {
            noUpdate = false;
            secondaryChange = false;
        }
        else
        {
            if (strcmp(station->calling, xStation->service[xStation->nextService].calling))
                noUpdate = false;
            for (int i = xStation->nextService; i < xStation->numServices; ++i)
            {
                if (strcmp(station->service[i].sTime, xStation->service[i].sTime) || strcmp(station->service[i].destination, xStation->service[i].destination))
                {
                    noUpdate = false;
                    if (i == 0 && strcmp(station->service[i].destination, xStation->service[i].destination))
                        secondaryChange = false;
                    break;
                }
                if (strcmp(station->service[i].swanageServiceType, xStation->service[i].serviceType))
                {
                    noUpdate = false;
                    if (i == 0)
                        secondaryChange = false;
                    break;
                }
            }
        }
    }
    else
    {
        firstDataLoad = false;
        noUpdate = false;
        secondaryChange = false;
    }

    UBaseType_t uxHighWaterMark = uxTaskGetStackHighWaterMark(NULL);
    if (noUpdate)
    {
        sprintf(js->lastResultMessage + strlen(js->lastResultMessage), "[DB] OK: NC D:%d T:%d S:%d %s", dataReceived, millis() - perfTimer, uxHighWaterMark, bChunked ? "C!" : "");
        return UPD_NO_CHANGE;
    }
    else
    {
        if (secondaryChange)
        {
            sprintf(js->lastResultMessage + strlen(js->lastResultMessage), "[DB] OK: SC D:%d T:%d S:%d %s", dataReceived, millis() - perfTimer, uxHighWaterMark, bChunked ? "C!" : "");
            return UPD_SEC_CHANGE;
        }
        else
        {
            sprintf(js->lastResultMessage + strlen(js->lastResultMessage), "[DB] OK: UP D:%d T:%d S:%d %s", dataReceived, millis() - perfTimer, uxHighWaterMark, bChunked ? "C!" : "");
            return UPD_SUCCESS;
        }
    }
}

void swanageDataClient::loadDepartures(rdStation *station)
{
    // copy everything back to the caller's structure
    station->numServices = xStation->numServices - xStation->nextService;
    strcpy(station->location, xStation->location);
    for (int i = xStation->nextService, j = 0; i < xStation->numServices; ++i, ++j)
    {
        strcpy(station->service[j].sTime, xStation->service[i].sTime);
        strcpy(station->service[j].destination, xStation->service[i].destination);
        strcpy(station->service[j].serviceId, xStation->service[i].serviceID);
        strcpy(station->service[j].swanageServiceType, xStation->service[i].serviceType);
        strlcpy(station->service[j].opco, xStation->service[i].serviceOperator, sizeof(station->service[0].opco));
        // Clear unused fields
        station->service[i].destinationCrs[0] = '\0';
        station->service[i].via[0] = '\0';
        station->service[i].viaCrs[0] = '\0';
        station->service[i].viaCrs2[0] = '\0';
        station->service[i].etd[0] = '\0';
        station->service[i].platform[0] = '\0';
        station->service[i].isCancelled = false;
        station->service[i].isDelayed = false;
        station->service[i].trainLength = 0;
        station->service[i].classesAvailable = 0;
        station->service[i].opcoId[0] = '\0';
        station->service[i].atPlatform = false;
        station->service[i].serviceType = 0;
        station->service[i].timeToStation = 0;
    }
    if (xStation->numServices)
    {
        strcpy(station->calling, xStation->service[xStation->nextService].calling);
        strcpy(station->origin, xStation->service[xStation->nextService].origin);
    }
    else
    {
        station->calling[0] = '\0';
        station->origin[0] = '\0';
    }

    // Clear unused fields
    station->platformAvailable = false;
    station->boardChanged = false;
    station->callingCrs[0] = '\0';
    station->originCrs[0] = '\0';
    station->serviceMessage[0] = '\0';
}

void swanageDataClient::deleteService(int x)
{

    if (x == xStation->numServices - 1)
    {
        // it's the last one so just reduce the count by one
        xStation->numServices--;
        return;
    }
    // shuffle the other services down
    for (int i = x; i < xStation->numServices - 1; ++i)
    {
        xStation->service[i] = xStation->service[i + 1];
    }
    xStation->numServices--;
}

int swanageDataClient::timeDiff(const char *a, const char *b)
{
    int hr_a, min_a;
    int hr_b, min_b;

    sscanf(a, "%d:%d", &hr_a, &min_a);
    sscanf(b, "%d:%d", &hr_b, &min_b);

    int mins_a = (hr_a * 60) + min_a;
    int mins_b = (hr_b * 60) + min_b;
    int diff = mins_a - mins_b;

    return diff;
}

void swanageDataClient::sanitiseData()
{

    int i = 0;
    while (i < xStation->numServices)
    {
        // Remove any services that are missing destinations/std/etd
        if (!xStation->service[i].destination[0] || !xStation->service[i].sTime[0])
            deleteService(i);
        else
            i++;
    }

    removeHtmlTags(xStation->location);
    replaceWord(xStation->location, MAXLOCATIONSIZE, "&amp;", "&");

    for (int i = 0; i < xStation->numServices; ++i)
    {
        // first change any &lt; &gt;
        removeHtmlTags(xStation->service[i].destination);
        replaceWord(xStation->service[i].destination, MAXLOCATIONSIZE, "&amp;", "&");
        if (i == 0)
        {
            removeHtmlTags(xStation->service[i].calling);
            replaceWord(xStation->service[i].calling, MAXCALLINGSIZE, "&amp;", "&");
            removeHtmlTags(xStation->service[i].origin);
            replaceWord(xStation->service[i].origin, MAXLOCATIONSIZE, "&amp;", "&");
        }
    }
}

void swanageDataClient::trimSpaces(char *text)
{
    if (!text)
        return;

    char *read = text;
    char *write = text;
    char *last_non_space = nullptr;

    // Skip leading whitespace
    while (std::isspace(static_cast<unsigned char>(*read)))
    {
        read++;
    }

    // Shift characters to the left and track the last non-space character
    while (*read != '\0')
    {
        *write = *read;
        if (!std::isspace(static_cast<unsigned char>(*write)))
        {
            last_non_space = write;
        }
        write++;
        read++;
    }

    // Null-terminate the string
    if (last_non_space)
    {
        *(last_non_space + 1) = '\0';
    }
    else
    {
        // The string was entirely whitespace or empty
        *text = '\0';
    }
}

void swanageDataClient::whitespace(char c) {}

void swanageDataClient::startDocument()
{
    js->currentPath[0] = '\0';
    js->arrayName[0] = '\0';
    js->objectCurrentKey[0] = '\0';
    js->currentKey[0] = '\0';
    inCallingPointsArray = 0;
    arrayNestLevel = 0;

    DEBUG_PRINTF("Start document\n");
}

void swanageDataClient::key(const char *key)
{
    strlcpy(js->currentKey, key, MAXKEYNAMESIZE);
    sprintf(js->currentPath, "%s/", js->objectCurrentKey);
    strlcat(js->currentPath, key, sizeof(js->currentPath));

    DEBUG_PRINTF("Key: %s\n", js->currentKey);
    DEBUG_PRINTF("Path: %s\n", js->currentPath);
}

void swanageDataClient::value(const char *value)
{
    DEBUG_PRINTF("Value: %s\n", value);

    if (fetchingDepartures)
    {
        if (inCallingPointsArray == 1)
        {
            if (strcmp(js->currentKey, "locationName") == 0)
            {
                DEBUG_PRINTF("*** Adding calling point: %s\n", value);

                // Save the current position of the end of the calling list
                prevEndCAL = endCAL;
                endCAL = xStation->service[id].calling + strlen(xStation->service[id].calling);
                catPos = 0;
                // Check if there's room to add another stopping point
                if ((strlen(xStation->service[id].calling) + strlen(value) + 13) < sizeof(xStation->service[0].calling))
                {
                    // Add the calling point, add a comma prefix if this isn't the first one
                    if (xStation->service[id].calling[0])
                    {
                        strcat(xStation->service[id].calling, ", ");
                    }
                    strcat(xStation->service[id].calling, value);
                    addedStopLocation = true;
                    numStoppingPoints++;
                    catPos = strlen(xStation->service[id].calling); // save position of time
                }

                DEBUG_PRINTF("*** Calling points: %s\n", xStation->service[id].calling);
                return;
            }
            else if (strcmp(js->currentKey, "st") == 0 && addedStopLocation)
            {
                DEBUG_PRINTF("*** Adding calling point time: %s\n", value);

                // Save the scheduled time of the calling point
                strlcpy(stcp, value, sizeof(stcp));
                // check there's still room to add the eta of the calling point and calling times are enabled
                if (addCallingTimes && stcp[0] && (strlen(xStation->service[id].calling) + strlen(stcp) + 4) < sizeof(xStation->service[0].calling))
                {
                    sprintf(xStation->service[id].calling + strlen(xStation->service[id].calling), " \x9A%s\x9C", stcp);
                }

                DEBUG_PRINTF("*** Calling points: %s\n", xStation->service[id].calling);
                return;
            }
        }
        else
        {
            if (strcmp(js->currentKey, "origin") == 0)
            {
                DEBUG_PRINTF("*** Adding origin: %s\n", value);
                strlcpy(xStation->service[id].origin, value, sizeof(xStation->service[0].origin));
                return;
            }
            else if (strcmp(js->currentKey, "serviceType") == 0)
            {
                DEBUG_PRINTF("*** Adding service type: %s\n", value);
                strlcpy(xStation->service[id].serviceType, value, sizeof(xStation->service[0].serviceType));
                return;
            }
            else if (strcmp(js->currentKey, "specialService") == 0)
            {
                xStation->service[id].specialService = (strcmp(value, "true") == 0);
                DEBUG_PRINTF("*** Special service: %d\n", xStation->service[id].specialService);
                return;
            }
            else if (strcmp(js->currentKey, "std") == 0)
            {
                DEBUG_PRINTF("*** Adding scheduled departure time: %s\n", value);
                strlcpy(xStation->service[id].sTime, value, sizeof(xStation->service[0].sTime));
                return;
            }
            else if (strcmp(js->currentKey, "destination") == 0)
            {
                DEBUG_PRINTF("*** Adding destination: %s\n", value);
                strlcpy(xStation->service[id].destination, value, sizeof(xStation->service[0].destination));
                return;
            }
            else if (strcmp(js->currentKey, "serviceID") == 0)
            {
                DEBUG_PRINTF("*** Adding service ID: %s\n", value);
                strlcpy(xStation->service[id].serviceID, value, sizeof(xStation->service[0].serviceID));

                // This should mark the end of this service, so check if we need to keep it and add it to the list
                if (xStation->numServices < MAXBOARDSERVICES)
                {
                    // Use the service type as the "destination" for special services, and the "destination" as the only calling point
                    if (xStation->service[id].specialService)
                    {
                        if (numStoppingPoints == 0)
                        {
                            strlcpy(xStation->service[id].calling, xStation->service[id].destination, sizeof(xStation->service[0].calling));
                            numStoppingPoints = 1;
                        }
                        strlcpy(xStation->service[id].destination, xStation->service[id].serviceType, sizeof(xStation->service[0].destination));
                    }
                    // If there are multiple stopping points, insert the "and" prior to the final destination
                    if (numStoppingPoints > 1 && endCAL != nullptr && strlen(xStation->service[id].calling) + 5 < sizeof(xStation->service[0].calling))
                    {
                        size_t tailLen = strlen(endCAL + 2) + 1;
                        memmove(endCAL + 5, endCAL + 2, tailLen);
                        memcpy(endCAL, " and ", 5);
                    }
                    else if (numStoppingPoints == 1 && strlen(xStation->service[id].calling) + 5 < sizeof(xStation->service[0].calling))
                    {
                        strcat(xStation->service[id].calling, " only");
                    }
                    xStation->numServices++;
                    id++;
                    numStoppingPoints = 0;
                    keepRoute = false;
                    endCAL = nullptr;
                    stcp[0] = '\0';
                }
                return;
            }
            else if (strcmp(js->currentKey, "stationName") == 0)
            {
                DEBUG_PRINTF("*** Adding station name: %s\n", value);
                strlcpy(xStation->location, value, sizeof(xStation->location));
                return;
            }
        }
    }
    else
    {
        // Loading service details
        if (strcmp(js->currentKey, "locationName") == 0 && inCallingPointsArray == 1)
        {
            DEBUG_PRINTF("*** Location name 2: %s\n", value);
            strlcpy(thisLocation.location, value, sizeof(thisLocation.location));
            thisLocation.scheduledTime[0] = '\0';
            return;
        }
        else if (strcmp(js->currentKey, "st") == 0 && inCallingPointsArray == 1)
        {
            DEBUG_PRINTF("*** Scheduled time 2: %s\n", value);
            strlcpy(thisLocation.scheduledTime, value, sizeof(thisLocation.scheduledTime));
            return;
        }
    }
}

void swanageDataClient::endArray()
{
    DEBUG_PRINTF("End array %d: %s\n", arrayNestLevel, js->arrayName);

    js->arrayName[0] = '\0';
    arrayNestLevel--;
    if (inCallingPointsArray)
    {
        inCallingPointsArray--; // Nest one level less
    }
    DEBUG_PRINTF("In calling points array: %d\n", inCallingPointsArray);
}

void swanageDataClient::endObject()
{
    DEBUG_PRINTF("End object: %s\n", js->objectCurrentKey);
    js->objectCurrentKey[0] = '\0';
}

void swanageDataClient::endDocument()
{
    DEBUG_PRINTF("End document\n");
}

void swanageDataClient::startArray()
{
    strcpy(js->arrayName, js->currentKey);
    arrayNestLevel++;
    if ((strcmp(js->arrayName, "subsequentCallingPoints") == 0 && fetchingDepartures) || (strcmp(js->arrayName, "previousCallingPoints") == 0 && !fetchingDepartures))
    {
        inCallingPointsArray = 1;
    }
    else if (inCallingPointsArray)
    {
        inCallingPointsArray++; // Nested array in calling array
    }

    DEBUG_PRINTF("Start array %d: %s\n", arrayNestLevel, js->arrayName);
    DEBUG_PRINTF("In calling points array: %d\n", inCallingPointsArray);
}

void swanageDataClient::startObject()
{
    strcpy(js->objectCurrentKey, js->currentKey);
    DEBUG_PRINTF("Start object: %s\n", js->objectCurrentKey);
}
