// ============================================================
//  server.cpp — Investopedia Web Server
//
//  - Per-user database: users/username.json
//  - User sets own starting balance at register
//  - Real prices: Alpha Vantage (har 60 sec) + simulation (har 2 sec)
//  - stock_data.csv bridge with stockmarket.exe
//  - Console: live ticker + buy/sell logs
//
//  Compile : g++ -std=c++14 -O2 -o server.exe server.cpp -lws2_32
//  Run     : .\server.exe
// ============================================================

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #define _WIN32_WINNT 0x0601
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #include <windows.h>
    #include <process.h>
    #include <direct.h>
    #pragma comment(lib, "ws2_32.lib")
    typedef int socklen_t;
#endif

#include <iostream>
#include <vector>
#include <string>
#include <iomanip>
#include <ctime>
#include <cstdlib>
#include <map>
#include <sstream>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cctype>

using namespace std;

// ================= CONFIG =================
const string STOCKS_FILE = "stock_data.csv";
const string TRADES_FILE = "trades.csv";
const string USERS_DIR   = "users";
const string AV_KEY      = "64G4CH9B6B34KB9S";
const string AV_HOST     = "www.alphavantage.co";
const double INR_RATE    = 83.0;
const int    SERVER_PORT = 8080;
const int    AV_INTERVAL = 60;

// ================= THREAD SAFETY =================
#ifdef _WIN32
CRITICAL_SECTION g_mkt_cs;
CRITICAL_SECTION g_con_cs;
class Lock {
    CRITICAL_SECTION* cs;
public:
    Lock(CRITICAL_SECTION* c) : cs(c) { EnterCriticalSection(cs); }
    ~Lock()                           { LeaveCriticalSection(cs);  }
};
#endif

volatile bool g_serverRunning = true;

// ================= COLORS =================
#ifdef _WIN32
class ConsoleColor {
    HANDLE h;
public:
    ConsoleColor() { h = GetStdHandle(STD_OUTPUT_HANDLE); }
    void setColor(int c) { SetConsoleTextAttribute(h, c); }
    void reset()         { SetConsoleTextAttribute(h, 7); }
} consoleColor;
#define RED    consoleColor.setColor(12)
#define GREEN  consoleColor.setColor(10)
#define YELLOW consoleColor.setColor(14)
#define CYAN   consoleColor.setColor(11)
#define WHITE  consoleColor.setColor(15)
#define RESET  consoleColor.reset()
#else
#define RED    cout << "\033[31m"
#define GREEN  cout << "\033[32m"
#define YELLOW cout << "\033[33m"
#define CYAN   cout << "\033[36m"
#define WHITE  cout << "\033[37m"
#define RESET  cout << "\033[0m"
#endif

// ================= STRUCTS =================
struct Stock {
    string symbol;
    string name;
    double price;
    double change;
    double changePercent;
    int    volume;
    vector<double> history;
};

struct WebUser {
    string              username;
    string              passwordHash;
    string              name;
    double              balance;
    double              initialBalance;
    map<string, int>    holdings;
    map<string, double> avgPrice;
};

// ================= GLOBALS =================
vector<Stock> g_stocks;

// ================= HELPERS =================
void sleepMs(int ms) { Sleep(ms); }

string formatMoney(double v) {
    ostringstream o; o << "Rs." << fixed << setprecision(2) << v; return o.str();
}

string trimStr(const string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    return a == string::npos ? "" : s.substr(a, b-a+1);
}

void ensureUsersDir() {
#ifdef _WIN32
    _mkdir(USERS_DIR.c_str());
#else
    mkdir(USERS_DIR.c_str(), 0755);
#endif
}

string userFilePath(const string& username) {
    return USERS_DIR + "/" + username + ".json";
}

// ================= MARKET INIT =================
void initMarket() {
    struct { const char* sym; const char* name; double price; } def[] = {
        {"AAPL","Apple Inc.",175.25},{"GOOGL","Google Inc.",138.75},
        {"MSFT","Microsoft Corp.",330.45},{"TSLA","Tesla Inc.",210.30},
        {"AMZN","Amazon Inc.",145.80},{"NVDA","NVIDIA Corp.",480.90},
        {"META","Meta Platforms",310.25},{"NFLX","Netflix Inc.",485.60},
        {"AMD","AMD Inc.",122.35},{"INTC","Intel Corp.",44.80}
    };
    g_stocks.clear();
    for (auto& d : def) {
        Stock s;
        s.symbol=d.sym; s.name=d.name; s.price=d.price;
        s.change=0; s.changePercent=0; s.volume=1000000;
        for (int i=0;i<30;i++) s.history.push_back(d.price*INR_RATE);
        g_stocks.push_back(s);
    }
}

// ================= CSV BRIDGE =================
// stockmarket.exe writes prices here — server reads and updates g_stocks
void loadFromCSV() {
    ifstream f(STOCKS_FILE);
    if (!f.is_open()) return;
    string line; getline(f, line); // skip header
    vector<Stock> newData;
    while (getline(f, line)) {
        if (line.empty()) continue;
        if (!line.empty() && line.back()=='\r') line.pop_back();
        stringstream ss(line);
        string sym,name,priceStr,changeStr,pctStr,volStr;
        getline(ss,sym,','); getline(ss,name,','); getline(ss,priceStr,',');
        getline(ss,changeStr,','); getline(ss,pctStr,','); getline(ss,volStr,',');
        if (sym.empty()||priceStr.empty()) continue;
        try {
            Stock s; s.symbol=trimStr(sym); s.name=trimStr(name);
            s.price=stod(priceStr);
            s.change=changeStr.empty()?0:stod(changeStr);
            s.changePercent=pctStr.empty()?0:stod(pctStr);
            s.volume=volStr.empty()?1000000:stoi(volStr);
            newData.push_back(s);
        } catch(...) { continue; }
    }
    f.close();
    if (newData.empty()) return;
    Lock lk(&g_mkt_cs);
    for (auto& ns : newData) {
        for (auto& os : g_stocks) {
            if (os.symbol==ns.symbol) {
                ns.history=os.history;
                ns.history.push_back(ns.price*INR_RATE);
                if (ns.history.size()>60) ns.history.erase(ns.history.begin());
                os=ns; break;
            }
        }
    }
}

// ================= SIMULATION =================
void simulatePrices() {
    for (auto& s : g_stocks) {
        double old=s.price;
        s.price += s.price * ((rand()%200)-100)/1000.0;
        if (s.price<1.0) s.price=1.0;
        s.change=s.price-old;
        s.changePercent=(s.change/old)*100.0;
        s.volume+=(rand()%10000)-5000;
        if (s.volume<100000) s.volume=100000;
        s.history.push_back(s.price*INR_RATE);
        if (s.history.size()>60) s.history.erase(s.history.begin());
    }
}

// ================= ALPHA VANTAGE =================
double fetchRealPrice(const string& symbol) {
    string req="GET /query?function=GLOBAL_QUOTE&symbol="+symbol+
               "&apikey="+AV_KEY+" HTTP/1.0\r\nHost: "+AV_HOST+"\r\nConnection: close\r\n\r\n";
    struct hostent* host=gethostbyname(AV_HOST.c_str());
    if (!host) return -1;
    SOCKET sock=socket(AF_INET,SOCK_STREAM,0);
    if (sock==INVALID_SOCKET) return -1;
    sockaddr_in addr={}; addr.sin_family=AF_INET; addr.sin_port=htons(80);
    addr.sin_addr=*((struct in_addr*)host->h_addr);
    if (connect(sock,(sockaddr*)&addr,sizeof(addr))<0) { closesocket(sock); return -1; }
    send(sock,req.c_str(),(int)req.size(),0);
    string resp; char buf[4096]; int bytes;
    while ((bytes=recv(sock,buf,sizeof(buf)-1,0))>0) { buf[bytes]=0; resp+=buf; }
    closesocket(sock);
    size_t pos=resp.find("\"05. price\""); if (pos==string::npos) return -1;
    pos=resp.find('"',resp.find(':',pos)+1)+1;
    size_t end=resp.find('"',pos); if (end==string::npos) return -1;
    try { return stod(resp.substr(pos,end-pos)); } catch(...) { return -1; }
}

void fetchAllRealPrices() {
    { Lock cl(&g_con_cs); YELLOW; cout<<"\n[AV] Fetching real prices...\n"; RESET; }
    int ok=0;
    // Pehle saare symbols copy karo — lock ke bahar
    vector<string> symbols;
    { Lock lk(&g_mkt_cs); for(auto& s:g_stocks) symbols.push_back(s.symbol); }

    for (auto& sym : symbols) {
        // Network call — NO lock held — server free rahega browser requests ke liye
        double p = fetchRealPrice(sym);

        if (p > 0) {
            // Sirf update karte waqt lock lo — thodi der ke liye
            { Lock lk(&g_mkt_cs);
              for (auto& s : g_stocks) {
                if (s.symbol == sym) {
                    double old=s.price; s.price=p;
                    s.change=p-old; s.changePercent=old>0?(s.change/old)*100.0:0;
                    s.history.push_back(p*INR_RATE);
                    if(s.history.size()>60) s.history.erase(s.history.begin());
                    break;
                }
              }
            }
            Lock cl(&g_con_cs); GREEN;
            cout<<"[AV] "<<sym<<" = "<<formatMoney(p*INR_RATE)<<"\n"; RESET; ok++;
        } else {
            Lock cl(&g_con_cs); YELLOW;
            cout<<"[AV] "<<sym<<" failed\n"; RESET;
        }
        sleepMs(200); // 500 se 200 kar diya — faster fetch
    }
    Lock cl(&g_con_cs); GREEN;
    cout<<"[AV] Done: "<<ok<<"/10\n"; RESET;
}
unsigned __stdcall avFetchThread(void*) { fetchAllRealPrices(); return 0; }

// ================= SHA-256 =================
typedef unsigned int u32; typedef unsigned long long u64;
static const u32 SHA_K[64]={
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define RR(x,n)(((x)>>(n))|((x)<<(32-(n))))
#define CH(x,y,z)(((x)&(y))^(~(x)&(z)))
#define MJ(x,y,z)(((x)&(y))^((x)&(z))^((y)&(z)))
#define E0(x)(RR(x,2)^RR(x,13)^RR(x,22))
#define E1(x)(RR(x,6)^RR(x,11)^RR(x,25))
#define G0(x)(RR(x,7)^RR(x,18)^((x)>>3))
#define G1(x)(RR(x,17)^RR(x,19)^((x)>>10))
string sha256(const string& in){
    u32 h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    vector<unsigned char> m(in.begin(),in.end()); u64 bits=m.size()*8; m.push_back(0x80);
    while(m.size()%64!=56)m.push_back(0);
    for(int i=7;i>=0;i--)m.push_back((bits>>(i*8))&0xff);
    for(size_t i=0;i<m.size();i+=64){
        u32 w[64];
        for(int j=0;j<16;j++)w[j]=(m[i+j*4]<<24)|(m[i+j*4+1]<<16)|(m[i+j*4+2]<<8)|m[i+j*4+3];
        for(int j=16;j<64;j++)w[j]=G1(w[j-2])+w[j-7]+G0(w[j-15])+w[j-16];
        u32 a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for(int j=0;j<64;j++){u32 t1=hh+E1(e)+CH(e,f,g)+SHA_K[j]+w[j],t2=E0(a)+MJ(a,b,c);hh=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;}
        h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=hh;
    }
    ostringstream r; for(int i=0;i<8;i++)r<<hex<<setw(8)<<setfill('0')<<h[i]; return r.str();
}

// ================= JSON HELPERS =================
string jsonEscape(const string& s){string o;for(char c:s){if(c=='"')o+="\\\"";else if(c=='\\')o+="\\\\";else o+=c;}return o;}
string jsonGetString(const string& obj,const string& key){
    size_t pos=obj.find("\""+key+"\""); if(pos==string::npos)return"";
    pos=obj.find(':',pos); pos=obj.find('"',pos); if(pos==string::npos)return"";
    size_t end=pos+1; while(end<obj.size()){if(obj[end]=='\\'){end+=2;continue;}if(obj[end]=='"')break;end++;}
    return obj.substr(pos+1,end-pos-1);
}
double jsonGetNumber(const string& obj,const string& key){
    size_t pos=obj.find("\""+key+"\""); if(pos==string::npos)return 0;
    pos=obj.find(':',pos)+1; while(pos<obj.size()&&(obj[pos]==' '||obj[pos]=='\t'))pos++;
    size_t end=pos; while(end<obj.size()&&(isdigit(obj[end])||obj[end]=='.'||obj[end]=='-'))end++;
    if(pos==end)return 0; return stod(obj.substr(pos,end-pos));
}
string urlDecode(const string& s){
    string o; for(size_t i=0;i<s.size();i++){
        if(s[i]=='+')o+=' ';
        else if(s[i]=='%'&&i+2<s.size()){int v;istringstream is(s.substr(i+1,2));is>>hex>>v;o+=static_cast<char>(v);i+=2;}
        else o+=s[i];} return o;
}
map<string,string> parseBody(const string& body){
    map<string,string> p;
    for(auto& k:vector<string>{"username","password","name","ticker"})p[k]=jsonGetString(body,k);
    double qty=jsonGetNumber(body,"quantity"),price=jsonGetNumber(body,"price"),
           bal=jsonGetNumber(body,"balance"),amt=jsonGetNumber(body,"amount");
    if(qty!=0){ostringstream os;os<<(int)qty;p["quantity"]=os.str();}
    if(price!=0){ostringstream os;os<<fixed<<setprecision(2)<<price;p["price"]=os.str();}
    if(bal!=0){ostringstream os;os<<fixed<<setprecision(2)<<bal;p["balance"]=os.str();}
    if(amt!=0){ostringstream os;os<<fixed<<setprecision(2)<<amt;p["balance"]=os.str();} // amount maps to balance
    return p;
}

// ================= PER-USER DATABASE =================
// Each user has their own file: users/username.json

// Appends a trade to trades.csv so terminal's Recent Activity stays in sync
void appendTradeToCSV(const string& username, const string& type, const string& ticker, int qty, double priceINR, double totalINR) {
    bool exists = false;
    { ifstream chk(TRADES_FILE); exists = chk.good(); }
    ofstream f(TRADES_FILE, ios::app);
    if (!f.is_open()) return;
    if (!exists) f << "username,type,symbol,quantity,price,total,time\n";
    // timestamp
    time_t now = time(nullptr); char buf[32];
    struct tm* t = localtime(&now);
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", t);
    f << username << "," << type << "," << ticker << "," << qty << ","
      << fixed << setprecision(2) << priceINR << ","
      << fixed << setprecision(2) << totalINR << ","
      << buf << "\n";
}

void saveUser(const WebUser& u) {
    ensureUsersDir();
    ofstream f(userFilePath(u.username));
    f<<"{\n"
     <<"  \"username\":\""<<jsonEscape(u.username)<<"\",\n"
     <<"  \"password\":\""<<u.passwordHash<<"\",\n"
     <<"  \"name\":\""<<jsonEscape(u.name)<<"\",\n"
     <<"  \"balance\":"<<fixed<<setprecision(2)<<u.balance<<",\n"
     <<"  \"initialBalance\":" <<fixed<<setprecision(2)<<u.balance<<",\n"
     <<"  \"portfolio\":[\n";
    bool first=true;
    for(auto& h:u.holdings){
        if(!first)f<<",\n"; first=false;
        double avg=u.avgPrice.count(h.first)?u.avgPrice.at(h.first):0;
        f<<"    {\"ticker\":\""<<h.first<<"\",\"quantity\":"<<h.second
         <<",\"avgBuyPrice\":"<<fixed<<setprecision(2)<<avg<<"}";
    }
    f<<"\n  ]\n}\n";
}

bool loadUser(const string& username, WebUser& u) {
    ifstream file(userFilePath(username));
    if (!file.is_open()) return false;
    ostringstream ss; ss<<file.rdbuf(); string c=ss.str(); file.close();
    u.username     = jsonGetString(c,"username");
    u.passwordHash = jsonGetString(c,"password");
    u.name         = jsonGetString(c,"name");
    u.balance         = jsonGetNumber(c,"balance");
    u.initialBalance  = jsonGetNumber(c,"initialBalance");
    if (u.initialBalance <= 0) u.initialBalance = u.balance;
    u.holdings.clear(); u.avgPrice.clear();
    size_t pp=c.find("\"portfolio\"");
    if(pp!=string::npos){pp=c.find('[',pp);if(pp!=string::npos){pp++;
        while(pp<c.size()){size_t is=c.find('{',pp);if(is==string::npos)break;
            int d=0;size_t ie=is;
            for(size_t ii=is;ii<c.size();ii++){if(c[ii]=='{')d++;else if(c[ii]=='}'){d--;if(d==0){ie=ii;break;}}}
            string item=c.substr(is,ie-is+1);
            string ticker=jsonGetString(item,"ticker");
            int qty=(int)jsonGetNumber(item,"quantity");
            double avg=jsonGetNumber(item,"avgBuyPrice");
            if(!ticker.empty()){u.holdings[ticker]=qty;u.avgPrice[ticker]=avg;}
            pp=ie+1;}}}
    return !u.username.empty();
}

bool userExists(const string& username) {
    ifstream f(userFilePath(username)); return f.good();
}

// ================= HTTP HELPERS =================
string makeResponse(int code,const string& body,const string& ct="application/json"){
    static map<int,string> st={{200,"OK"},{400,"Bad Request"},{401,"Unauthorized"},{404,"Not Found"}};
    string s=st.count(code)?st[code]:"Error";
    ostringstream r;
    r<<"HTTP/1.1 "<<code<<" "<<s<<"\r\nContent-Type: "<<ct<<"\r\n"
     <<"Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
     <<"Access-Control-Allow-Headers: Content-Type\r\nContent-Length: "<<body.size()<<"\r\nConnection: close\r\n\r\n"<<body;
    return r.str();
}
string okJson(const string& m){return"{\"success\":true,\"message\":\""+m+"\"}";}
string errJson(const string& m){return"{\"success\":false,\"message\":\""+m+"\"}";}
string serveFile(const string& path,const string& mime){
    ifstream f(path,ios::binary);if(!f.is_open())return"";
    ostringstream c;c<<f.rdbuf();return makeResponse(200,c.str(),mime);
}

// ================= JSON BUILDERS =================
string buildStocksJson(){
    ostringstream j; j<<fixed<<setprecision(2); j<<"{\"stocks\":[";
    for(size_t i=0;i<g_stocks.size();i++){
        const auto& s=g_stocks[i];
        j<<"{"<<"\"symbol\":\""<<s.symbol<<"\","<<"\"name\":\""<<s.name<<"\","
         <<"\"priceINR\":"<<(s.price*INR_RATE)<<","<<"\"changeINR\":"<<(s.change*INR_RATE)<<","
         <<"\"changePercent\":"<<s.changePercent<<","<<"\"volume\":"<<s.volume<<",\"history\":[";
        for(size_t k=0;k<s.history.size();k++){j<<fixed<<setprecision(2)<<s.history[k];if(k+1<s.history.size())j<<",";}
        j<<"]}";if(i+1<g_stocks.size())j<<",";
    }
    j<<"]}";return j.str();
}

string buildUserJson(const WebUser& u){
    ostringstream j; j<<fixed<<setprecision(2);
    j<<"{\"balance\":"<<u.balance<<",\"name\":\""<<jsonEscape(u.name)<<"\",\"portfolio\":[";
    bool first=true;
    for(auto& h:u.holdings){if(!first)j<<",";first=false;
        double avg=u.avgPrice.count(h.first)?u.avgPrice.at(h.first):0;
        j<<"{\"ticker\":\""<<h.first<<"\",\"quantity\":"<<h.second<<",\"avgBuyPrice\":"<<avg<<"}";}
    j<<"]}";return j.str();
}

// ================= ROUTES =================
string handleRoute(const string& method,const string& path,const string& query,const string& body){

    // Static files
    if(method=="GET"&&(path=="/"||path=="/index.html")){
        string r=serveFile("../frontend/index.html","text/html; charset=utf-8");
        if(r.empty())r=serveFile("frontend/index.html","text/html; charset=utf-8");
        return r.empty()?makeResponse(404,errJson("index.html not found")):r;
    }
    if(method=="GET"&&path=="/script.js"){
        string r=serveFile("../frontend/script.js","application/javascript");
        if(r.empty())r=serveFile("frontend/script.js","application/javascript");
        return r.empty()?makeResponse(404,errJson("script.js not found")):r;
    }
    if(method=="GET"&&path=="/style.css"){
        string r=serveFile("../frontend/style.css","text/css");
        if(r.empty())r=serveFile("frontend/style.css","text/css");
        return r.empty()?makeResponse(404,errJson("style.css not found")):r;
    }

    // Live prices
    if(method=="GET"&&path=="/stocks"){
        Lock lk(&g_mkt_cs);
        return makeResponse(200,buildStocksJson());
    }

    // Register — user sets own balance
    if(method=="POST"&&path=="/register"){
        auto p=parseBody(body);
        if(p["username"].empty()||p["password"].empty()||p["name"].empty()||p["balance"].empty())
            return makeResponse(400,errJson("All fields required including starting balance"));
        double bal=stod(p["balance"]);
        if(bal<=0) return makeResponse(400,errJson("Balance must be greater than 0"));
        if(userExists(p["username"])) return makeResponse(400,errJson("Username already taken"));
        WebUser u; u.username=p["username"]; u.passwordHash=sha256(p["password"]);
        u.name=p["name"]; u.balance=bal; u.initialBalance=bal;
        saveUser(u);
        {Lock cl(&g_con_cs);GREEN;cout<<"\n[WEB] Registered: "<<p["username"]<<" | Balance: "<<formatMoney(bal)<<"\n";RESET;}
        return makeResponse(200,okJson("Account created!"));
    }

    // Login
    if(method=="POST"&&path=="/login"){
        auto p=parseBody(body);
        if(p["username"].empty()||p["password"].empty()) return makeResponse(400,errJson("Fields required"));
        WebUser u;
        if(!loadUser(p["username"],u)) return makeResponse(401,errJson("User not found"));
        if(u.passwordHash!=sha256(p["password"])) return makeResponse(401,errJson("Wrong password"));
        ostringstream j; j<<fixed<<setprecision(2);
        j<<"{\"success\":true,\"username\":\""<<jsonEscape(u.username)<<"\","
         <<"\"name\":\""<<jsonEscape(u.name)<<"\",\"balance\":"<<u.balance<<"}";
        {Lock cl(&g_con_cs);CYAN;cout<<"\n[WEB] Login: "<<u.username<<"\n";RESET;}
        return makeResponse(200,j.str());
    }

    // Portfolio
    if(method=="GET"&&path=="/portfolio"){
        string username; istringstream qs(query); string token;
        while(getline(qs,token,'&')){size_t eq=token.find('=');if(eq!=string::npos&&token.substr(0,eq)=="username")username=urlDecode(token.substr(eq+1));}
        if(username.empty()) return makeResponse(400,errJson("Username required"));
        WebUser u; if(!loadUser(username,u)) return makeResponse(404,errJson("User not found"));
        return makeResponse(200,buildUserJson(u));
    }

    // Buy
    if(method=="POST"&&path=="/buy"){
        auto p=parseBody(body);
        if(p["username"].empty()||p["ticker"].empty()||p["quantity"].empty()||p["price"].empty())
            return makeResponse(400,errJson("Invalid buy request"));
        int qty=stoi(p["quantity"]); double price=stod(p["price"]);
        if(qty<=0||price<=0) return makeResponse(400,errJson("Invalid qty or price"));
        WebUser u; if(!loadUser(p["username"],u)) return makeResponse(404,errJson("User not found"));
        double cost=price*qty;
        if(u.balance<cost){ostringstream e;e<<fixed<<setprecision(2);e<<"Need Rs."<<cost<<" have Rs."<<u.balance;return makeResponse(400,errJson(e.str()));}
        int oq=u.holdings[p["ticker"]]; double oa=u.avgPrice.count(p["ticker"])?u.avgPrice[p["ticker"]]:price; int nq=oq+qty;
        u.avgPrice[p["ticker"]]=(oa*oq+price*qty)/nq; u.holdings[p["ticker"]]=nq; u.balance-=cost;
        saveUser(u);
        appendTradeToCSV(p["username"], "BUY", p["ticker"], qty, price, cost);
        {Lock cl(&g_con_cs);GREEN;cout<<"\n[WEB] BUY "<<qty<<"x "<<p["ticker"]<<" @ Rs."<<price<<" | "<<p["username"]<<"\n";RESET;}
        return makeResponse(200,buildUserJson(u));
    }

    // Sell
    if(method=="POST"&&path=="/sell"){
        auto p=parseBody(body);
        if(p["username"].empty()||p["ticker"].empty()||p["quantity"].empty()||p["price"].empty())
            return makeResponse(400,errJson("Invalid sell request"));
        int qty=stoi(p["quantity"]); double price=stod(p["price"]);
        if(qty<=0||price<=0) return makeResponse(400,errJson("Invalid qty or price"));
        WebUser u; if(!loadUser(p["username"],u)) return makeResponse(404,errJson("User not found"));
        int owned=u.holdings.count(p["ticker"])?u.holdings[p["ticker"]]:0;
        if(owned<qty) return makeResponse(400,errJson("Not enough shares. You own: "+to_string(owned)));
        u.holdings[p["ticker"]]-=qty;
        if(u.holdings[p["ticker"]]==0)u.holdings.erase(p["ticker"]);
        u.balance+=price*qty; saveUser(u);
        appendTradeToCSV(p["username"], "SELL", p["ticker"], qty, price, price*qty);
        {Lock cl(&g_con_cs);RED;cout<<"\n[WEB] SELL "<<qty<<"x "<<p["ticker"]<<" @ Rs."<<price<<" | "<<p["username"]<<"\n";RESET;}
        return makeResponse(200,buildUserJson(u));
    }

    // Add Money
    if(method=="POST"&&path=="/addmoney"){
        auto p=parseBody(body);
        if(p["username"].empty()||p["balance"].empty())
            return makeResponse(400,errJson("Invalid request"));
        double amount=stod(p["balance"]);
        if(amount<=0) return makeResponse(400,errJson("Amount must be > 0"));
        WebUser u; if(!loadUser(p["username"],u)) return makeResponse(404,errJson("User not found"));
        u.balance+=amount; saveUser(u);
        {Lock cl(&g_con_cs);GREEN;cout<<"\n[WEB] ADD MONEY Rs."<<amount<<" | "<<p["username"]<<"\n";RESET;}
        ostringstream j; j<<fixed<<setprecision(2);
        j<<"{\"success\":true,\"balance\":"<<u.balance<<"}";
        return makeResponse(200,j.str());
    }

    // Withdraw Money
    if(method=="POST"&&path=="/withdraw"){
        auto p=parseBody(body);
        if(p["username"].empty()||p["balance"].empty())
            return makeResponse(400,errJson("Invalid request"));
        double amount=stod(p["balance"]);
        if(amount<=0) return makeResponse(400,errJson("Amount must be > 0"));
        WebUser u; if(!loadUser(p["username"],u)) return makeResponse(404,errJson("User not found"));
        if(u.balance<amount) return makeResponse(400,errJson("Insufficient balance"));
        u.balance-=amount; saveUser(u);
        {Lock cl(&g_con_cs);YELLOW;cout<<"\n[WEB] WITHDRAW Rs."<<amount<<" | "<<p["username"]<<"\n";RESET;}
        ostringstream j; j<<fixed<<setprecision(2);
        j<<"{\"success\":true,\"balance\":"<<u.balance<<"}";
        return makeResponse(200,j.str());
    }

    // Per-user trade history — last 5 records (both terminal + web trades)
    if(method=="GET"&&path=="/trades"){
        string username; istringstream qs(query); string token;
        while(getline(qs,token,'&')){size_t eq=token.find('=');if(eq!=string::npos&&token.substr(0,eq)=="username")username=urlDecode(token.substr(eq+1));}
        if(username.empty()) return makeResponse(400,errJson("Username required"));
        ifstream f(TRADES_FILE);
        vector<string> matched;
        if(f.is_open()){
            string line; getline(f,line); // skip header
            bool hasUsername=(line.find("username")!=string::npos);
            while(getline(f,line)){
                if(line.empty())continue;
                if(!line.empty()&&line.back()=='\r')line.pop_back();
                if(hasUsername){
                    size_t c1=line.find(',');
                    if(c1==string::npos)continue;
                    if(line.substr(0,c1)!=username)continue;
                    matched.push_back(line.substr(c1+1));
                } else {
                    matched.push_back(line);
                }
            }
            f.close();
        }
        int start=max(0,(int)matched.size()-5);
        ostringstream j; j<<"{\"trades\":[";
        bool first=true;
        for(int i=start;i<(int)matched.size();i++){
            stringstream ss(matched[i]);
            string type,sym,qty,price,total,tim;
            getline(ss,type,',');getline(ss,sym,',');getline(ss,qty,',');
            getline(ss,price,',');getline(ss,total,',');getline(ss,tim);
            if(type.empty()||sym.empty())continue;
            if(!first)j<<","; first=false;
            j<<"{\"type\":\""<<type<<"\",\"symbol\":\""<<sym<<"\","
             <<"\"quantity\":"<<qty<<",\"price\":"<<price<<","
             <<"\"total\":"<<total<<",\"time\":\""<<tim<<"\"}";
        }
        j<<"]}";
        return makeResponse(200,j.str());
    }

    return makeResponse(404,errJson("Route not found"));
}

// ================= HTTP CLIENT THREAD =================
struct ClientData { SOCKET sock; };
unsigned __stdcall handleClientThread(void* arg){
    SOCKET sock=((ClientData*)arg)->sock; delete(ClientData*)arg;
    char buf[32768]={0}; int bytes=recv(sock,buf,sizeof(buf)-1,0);
    if(bytes>0){
        string raw(buf,bytes);
        istringstream rs(raw); string fl; getline(rs,fl);
        istringstream ls(fl); string method,fp; ls>>method>>fp;
        string path=fp,query=""; size_t qp=fp.find('?');
        if(qp!=string::npos){query=fp.substr(qp+1);path=fp.substr(0,qp);}
        if(method=="OPTIONS"){
            string cors="HTTP/1.1 200 OK\r\nAccess-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\nAccess-Control-Allow-Headers: Content-Type\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            send(sock,cors.c_str(),(int)cors.size(),0);
        } else {
            string body=""; size_t he=raw.find("\r\n\r\n");
            if(he!=string::npos){string hdr=raw.substr(0,he);size_t cl=hdr.find("Content-Length:");
                if(cl==string::npos)cl=hdr.find("content-length:");
                if(cl!=string::npos){int len=stoi(hdr.substr(hdr.find(':',cl)+1));if(len>0)body=raw.substr(he+4,len);}}
            string resp=handleRoute(method,path,query,body);
            send(sock,resp.c_str(),(int)resp.size(),0);
        }
    }
    closesocket(sock); return 0;
}

// ================= MARKET UPDATE THREAD =================
unsigned __stdcall marketUpdateThread(void*){
    int tick=0,avTick=0;
    while(g_serverRunning){
        sleepMs(2000); tick++; avTick+=2;
        loadFromCSV();                  // read from stockmarket.exe's CSV
        {Lock lk(&g_mkt_cs); simulatePrices();}  // simulate between real fetches
        if(avTick>=AV_INTERVAL){ avTick=0;
            HANDLE h=(HANDLE)_beginthreadex(NULL,0,avFetchThread,NULL,0,NULL);if(h)CloseHandle(h);}
        // Console ticker
        {Lock cl(&g_con_cs); Lock lk(&g_mkt_cs);
         cout<<"\r"; CYAN; cout<<"["<<setw(4)<<tick*2<<"s] "; RESET;
         for(const auto& s:g_stocks){if(s.change>=0)GREEN;else RED;
             cout<<s.symbol<<":"<<fixed<<setprecision(0)<<(s.price*INR_RATE)<<(s.change>=0?"+":"-")<<" ";}
         cout.flush(); RESET;}
    }
    return 0;
}

// ================= HTTP SERVER THREAD =================
unsigned __stdcall httpServerThread(void*){
    WSADATA wsa; WSAStartup(MAKEWORD(2,2),&wsa);
    SOCKET srv=socket(AF_INET,SOCK_STREAM,0); int opt=1;
    setsockopt(srv,SOL_SOCKET,SO_REUSEADDR,(char*)&opt,sizeof(opt));
    sockaddr_in addr={}; addr.sin_family=AF_INET; addr.sin_addr.s_addr=INADDR_ANY; addr.sin_port=htons(SERVER_PORT);
    if(bind(srv,(sockaddr*)&addr,sizeof(addr))<0){Lock cl(&g_con_cs);RED;cout<<"[ERROR] Port in use!\n";RESET;return 1;}
    listen(srv,20);
    {Lock cl(&g_con_cs);GREEN;
     cout<<"\n+================================================+\n"
        <<  "|  SERVER STARTED!                               |\n"
        <<  "|  Open in Chrome: http://localhost:8080         |\n"
        <<  "+================================================+\n";RESET;}
    while(g_serverRunning){
        sockaddr_in ca={}; int cl=sizeof(ca);
        SOCKET cs=accept(srv,(sockaddr*)&ca,(socklen_t*)&cl);
        if(cs==INVALID_SOCKET)continue;
        ClientData* cd=new ClientData(); cd->sock=cs;
        HANDLE th=(HANDLE)_beginthreadex(NULL,0,handleClientThread,cd,0,NULL);if(th)CloseHandle(th);
    }
    return 0;
}

unsigned __stdcall avStartupThread(void*){ sleepMs(3000); fetchAllRealPrices(); return 0; }

// ================= MAIN =================
int main(){
    srand(static_cast<unsigned int>(time(nullptr)));
    InitializeCriticalSection(&g_mkt_cs);
    InitializeCriticalSection(&g_con_cs);
    ensureUsersDir();

    CYAN;
    cout<<"============================================\n"
        <<"  Investopedia — Web Server\n"
        <<"  Alpha Vantage: real data har 60 sec\n"
        <<"  Per-user DB: users/<username>.json\n"
        <<"============================================\n"; RESET;

    initMarket();
    GREEN; cout<<"Market ready: "<<g_stocks.size()<<" stocks\n"; RESET;

    HANDLE h1=(HANDLE)_beginthreadex(NULL,0,httpServerThread,  NULL,0,NULL);
    HANDLE h2=(HANDLE)_beginthreadex(NULL,0,marketUpdateThread,NULL,0,NULL);
    HANDLE h3=(HANDLE)_beginthreadex(NULL,0,avStartupThread,   NULL,0,NULL);
    if(h1)CloseHandle(h1); if(h2)CloseHandle(h2); if(h3)CloseHandle(h3);

    cout<<"\nPress Q + Enter to stop.\n\n";
    string input;
    while(getline(cin,input)){ if(input=="Q"||input=="q")break; }
    g_serverRunning=false;
    DeleteCriticalSection(&g_mkt_cs); DeleteCriticalSection(&g_con_cs);
    WSACleanup(); return 0;
}//g++ -std=c++14 -O2 -o server.exe server.cpp -lws2_32