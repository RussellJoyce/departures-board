/*
 * Departures Board / Matrix Departures Board / Departures Board +
 * (c) 2026 Gadec Software
 *
 * swanageDataClient Library
 *
 * https://github.com/gadec-uk
 *
 * This work is licensed under Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International.
 * To view a copy of this license, visit https://creativecommons.org/licenses/by-nc-sa/4.0/
 */

#pragma once
#include "JsonListenerGS.h"
#include "JsonStreamingParserGS.h"
#include <sharedDataStructs.h>
#include <responseCodes.h>

#define MAXHOSTSIZE 48
#define MAXAPIURLSIZE 48
#define MAXPLATFORMFILTERSIZE 25

class swanageDataClient: public JsonListenerGS {

    private:

        struct swanageLocation {
          char location[MAXLOCATIONSIZE];
          char scheduledTime[6];
        };

        const char* apiHost = "swanage.russellj.co.uk";
        const char* timetableApi = "/api/";

        int inCallingPointsArray = 0;
        int arrayNestLevel = 0;
        bool fetchingDepartures;
        swanageStation* xStation = nullptr;
        sharedBufferSpace* js = nullptr;

        swanageLocation thisLocation;
        swanageLocation lastLocation;

        bool addedStopLocation = false;
        int id=0;
        int numStoppingPoints=0;
        bool serviceArrived = false;
        bool addCallingTimes;

        bool firstDataLoad;

        bool keepRoute = false;

        char stcp[6];
        char *endCAL;
        char *prevEndCAL;
        int catPos;

        static bool compareTimes(const swanageService& a, const swanageService& b);
        void removeHtmlTags(char* input);
        void replaceWord(char* input, size_t inputSize, const char* target, const char* replacement);
        void pruneFromPhrase(char* input, const char* target);
        void fixFullStop(char* input);
        void sanitiseData();
        void deleteService(int x);
        void trim(char* &start, char* &end);
        bool equalsIgnoreCase(const char* a, int a_len, const char* b);
        bool serviceMatchesFilter(const char* filter, const char* serviceId);
        bool getCrsCode(const char *callingList, const char *crsList, const char *viaSearchLocation, char *crs);
        bool split_location(const char* src, const char* joiner, char* left, char* right);
        void trimSpaces(char *text);
        int getServiceDetails(const char *serviceID, String apiToken);

        virtual void whitespace(char c);
        virtual void startDocument();
        virtual void key(const char *key);
        virtual void value(const char *value);
        virtual void endArray();
        virtual void endObject();
        virtual void endDocument();
        virtual void startArray();
        virtual void startObject();

    public:
        swanageDataClient(swanageStation *station, sharedBufferSpace *sharedBuffer);
        int timeDiff(const char *scheduled, const char *actual);
        int fetchDepartures(rdStation *station, const char *stationId, const char *stationName, bool includeCallingTimes);
        void loadDepartures(rdStation *station);
};