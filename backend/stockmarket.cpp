// Stock Market Trading Platform
// Console-based simulator for buying and selling stocks

#include <iostream>
#include <vector>
#include <string>
#include <iomanip>
#include <ctime>
#include <cstdlib>
#include <map>
#include <algorithm>
#include <limits>
#include <thread>
#include <chrono>
#include <cmath>
#include <sstream>
#include <cctype>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#endif
using namespace std;
string trim(string text) {
    while (!text.empty() && (text.back() == '\r' || text.back() == '\n' || text.back() == ' ' || text.back() == '\t')) {
        text.pop_back();
    }

    size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t')) {
        start++;
    }

    return text.substr(start);
}
// ================= FILE NAMES =================
const string STOCKS_FILE = "stock_data.csv";
const string TRADES_FILE = "trades.csv";
const string USERS_DIR   = "users";            // per-user JSON files — same as server.exe
const double INR_RATE    = 83.0;               // USD to INR — must match server.cpp

// ================= COLOR SETUP =================
#ifdef _WIN32
class ConsoleColor {
private:
    HANDLE hConsole;

public:
    ConsoleColor() {
        hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
    }

    void setColor(int color) {
        SetConsoleTextAttribute(hConsole, color);
    }

    void reset() {
        SetConsoleTextAttribute(hConsole, 7);
    }
};

ConsoleColor consoleColor;

#define RED consoleColor.setColor(12)
#define GREEN consoleColor.setColor(10)
#define YELLOW consoleColor.setColor(14)
#define CYAN consoleColor.setColor(11)
#define MAGENTA consoleColor.setColor(13)
#define WHITE consoleColor.setColor(15)
#define BLUE consoleColor.setColor(9)
#define RESET consoleColor.reset()
#else
#define RED cout << "\033[31m"
#define GREEN cout << "\033[32m"
#define YELLOW cout << "\033[33m"
#define CYAN cout << "\033[36m"
#define MAGENTA cout << "\033[35m"
#define WHITE cout << "\033[37m"
#define BLUE cout << "\033[34m"
#define RESET cout << "\033[0m"
#endif

// ================= HELPERS =================
void sleepMilliseconds(int ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    usleep(ms * 1000);
#endif
}
void showLoading(const string& message) {
    cout << "\n" << message;
    for (int i = 0; i < 3; i++) {
        cout << ".";
        cout.flush();
        sleepMilliseconds(250);
    }
    cout << " done\n";
}
string formatMoney(double amount) {
    ostringstream out;
    out << "Rs. " << fixed << setprecision(2) << amount;
    return out.str();
}
string formatSignedMoney(double amount) {
    ostringstream out;
    if (amount >= 0) {
        out << "+Rs. " << fixed << setprecision(2) << amount;
    } else {
        out << "-Rs. " << fixed << setprecision(2) << fabs(amount);
    }
    return out.str();
}
string formatSignedNumber(double value) {
    ostringstream out;
    if (value > 0) {
        out << "+";
    }
    out << fixed << setprecision(2) << value;
    return out.str();
}

string getCurrentTimeString() {
    time_t now = time(nullptr);
    char buf[64];

#if defined(_MSC_VER)
    tm localTm;
    localtime_s(&localTm, &now);
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &localTm);
#else
    tm* localTm = localtime(&now);
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", localTm);
#endif
    return string(buf);
}
void toUpperCase(string& text) {
    transform(text.begin(), text.end(), text.begin(),
              [](unsigned char c) { return static_cast<char>(toupper(c)); });
}
void printDivider(int width = 78, char ch = '=') {
    cout << string(width, ch) << "\n";
}
string makeGraphBar(double changePercent) {
    int barLength = static_cast<int>(round(fabs(changePercent) * 2.5));
    if (barLength < 2) {
        barLength = 2;
    }
    string bar;
    for (int i = 0; i < barLength - 1; i++) {
        bar += "~";
    }
    bar += ">";
    return bar;
}

// ================= STOCK =================
struct Stock {
    string symbol;
    string name;
    double price;
    double change;
    double changePercent;
    int volume;

    Stock(string s, string n, double p)
        : symbol(s), name(n), price(p), change(0.0), changePercent(0.0), volume(1000000) {}

    void updatePrice() {
        double oldPrice = price;
        double percentMove = ((rand() % 200) - 100) / 1000.0;
        price += price * percentMove;
        if (price < 1.0) {
            price = 1.0;
        }

        change = price - oldPrice;
        changePercent = (change / oldPrice) * 100.0;

        volume += (rand() % 50000) - 25000;
        if (volume < 100000) {
            volume = 100000;
        }
    }
};

// ================= TRADE =================
struct Trade {
    string symbol;
    string type;
    int quantity;
    double price;
    double total;
    string time;
};

// ================= JSON HELPERS =================
string jsonEscape(const string& s) {
    string out;
    for (char c : s) {
        if      (c == '"')  out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else                out += c;
    }
    return out;
}

string jsonGetString(const string& obj, const string& key) {
    size_t pos = obj.find("\"" + key + "\"");
    if (pos == string::npos) return "";
    pos = obj.find(':', pos);
    pos = obj.find('"', pos);
    if (pos == string::npos) return "";
    size_t end = pos + 1;
    while (end < obj.size()) {
        if (obj[end] == '\\') { end += 2; continue; }
        if (obj[end] == '"')  break;
        end++;
    }
    return obj.substr(pos + 1, end - pos - 1);
}

double jsonGetNumber(const string& obj, const string& key) {
    size_t pos = obj.find("\"" + key + "\"");
    if (pos == string::npos) return 0;
    pos = obj.find(':', pos) + 1;
    while (pos < obj.size() && (obj[pos] == ' ' || obj[pos] == '\t')) pos++;
    size_t end = pos;
    while (end < obj.size() && (isdigit(obj[end]) || obj[end] == '.' || obj[end] == '-')) end++;
    if (pos == end) return 0;
    return stod(obj.substr(pos, end - pos));
}

// SHA-256 — same as server.cpp so passwords match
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

// ================= PORTFOLIO =================
// Uses users/username.json — SAME FILE as server.exe
// Ek jagah buy karo → dono mein dikhe
class Portfolio {
private:
    string              username;
    string              name;
    string              passwordHash;
    double              balance;
    double              initialBalance;
    map<string, int>    holdings;
    map<string, double> avgPrice;
    vector<Trade>       tradeHistory;

    // Per-user file path — same as server.cpp
    string userFilePath() const {
        return USERS_DIR + "/" + username + ".json";
    }

    void ensureUsersDir() const {
#ifdef _WIN32
        _mkdir(USERS_DIR.c_str());
#else
        mkdir(USERS_DIR.c_str(), 0755);
#endif
    }

    // Save to users/username.json — server.exe bhi yahi padhta hai
    void saveUser() const {
        ensureUsersDir();
        ofstream f(userFilePath());
        if (!f.is_open()) return;
        f << "{\n"
          << "  \"username\":\"" << jsonEscape(username) << "\",\n"
          << "  \"password\":\"" << passwordHash         << "\",\n"
          << "  \"name\":\""     << jsonEscape(name)     << "\",\n"
          << "  \"balance\":"    << fixed << setprecision(2) << balance << ",\n"
          << "  \"initialBalance\":" << fixed << setprecision(2) << initialBalance << ",\n"
          << "  \"portfolio\":[\n";
        bool first = true;
        for (auto& h : holdings) {
            if (!first) f << ",\n"; first = false;
            double avg = avgPrice.count(h.first) ? avgPrice.at(h.first) : 0;
            f << "    {\"ticker\":\"" << h.first << "\","
              << "\"quantity\":"      << h.second << ","
              << "\"avgBuyPrice\":"   << fixed << setprecision(2) << avg << "}";
        }
        f << "\n  ]\n}\n";
    }

    void appendTradeToFile(const Trade& trade) {
        bool exists = false;
        ifstream check(TRADES_FILE); exists = check.good(); check.close();
        ofstream file(TRADES_FILE, ios::app);
        if (!file.is_open()) return;
        if (!exists) file << "username,type,symbol,quantity,price,total,time\n";
        file << username       << ","
             << trade.type     << ","
             << trade.symbol   << ","
             << trade.quantity << ","
             << fixed << setprecision(2) << trade.price << ","
             << fixed << setprecision(2) << trade.total << ","
             << trade.time     << "\n";
        file.close();
    }

public:
    Portfolio() : balance(0), initialBalance(0) {}

    string getUsername()      const { return username; }
    string getName()          const { return name; }
    double getBalance()       const { return balance; }
    double getInitialBalance() const { return initialBalance; }
    const map<string, int>&  getHoldings() const { return holdings; }
    const vector<Trade>&     getHistory()  const { return tradeHistory; }

    // Login — reads users/username.json (same file server.exe writes)
    bool login(const string& uname, const string& pass) {
        ensureUsersDir();

        // Try multiple paths in case server.exe and stockmarket.exe run from different dirs
        vector<string> candidates = {
            USERS_DIR + "/" + uname + ".json",
            "../users/" + uname + ".json",
            "backend/users/" + uname + ".json"
        };

        string filePath;
        ifstream file;
        for (const auto& p : candidates) {
            ifstream test(p);
            if (test.good()) { filePath = p; break; }
        }

        if (filePath.empty()) {
            cout << "\nUser \'" << uname << "\' not found.\n";
            cout << "Looked in: users/" << uname << ".json (and ../users/, backend/users/)\n";
            cout << "Make sure:\n";
            cout << "  1. server.exe is running\n";
            cout << "  2. You registered at http://localhost:8080\n";
            cout << "  3. Both server.exe and stockmarket.exe are run from the SAME folder (backend/)\n";
            return false;
        }

        file.open(filePath);
        if (!file.is_open()) {
            cout << "Could not open: " << filePath << "\n";
            return false;
        }
        ostringstream ss; ss << file.rdbuf(); file.close();
        string c = ss.str();

        string storedHash = jsonGetString(c, "password");
        if (storedHash != sha256(pass)) {
            cout << "Wrong password.\n";
            return false;
        }

        // Load all user data from JSON
        username      = trim(uname);  // trim whitespace/\r just in case
        passwordHash  = storedHash;
        name          = jsonGetString(c, "name");
        balance        = jsonGetNumber(c, "balance");
        double savedInit = jsonGetNumber(c, "initialBalance");
        initialBalance = (savedInit > 0) ? savedInit : balance;
        holdings.clear();
        avgPrice.clear();

        // Parse portfolio array
        size_t pp = c.find("\"portfolio\"");
        if (pp != string::npos) {
            pp = c.find('[', pp);
            if (pp != string::npos) { pp++;
                while (pp < c.size()) {
                    size_t is = c.find('{', pp); if (is == string::npos) break;
                    int d=0; size_t ie=is;
                    for (size_t ii=is; ii<c.size(); ii++) {
                        if (c[ii]=='{') d++; else if (c[ii]=='}') { d--; if(d==0){ie=ii;break;} }
                    }
                    string item   = c.substr(is, ie-is+1);
                    string ticker = jsonGetString(item, "ticker");
                    int    qty    = (int)jsonGetNumber(item, "quantity");
                    double avg    = jsonGetNumber(item, "avgBuyPrice");
                    if (!ticker.empty()) { holdings[ticker]=qty; avgPrice[ticker]=avg; }
                    pp = ie+1;
                }
            }
        }

        loadTradeHistory();
        return true;
    }

    void loadTradeHistory() {
        ifstream file(TRADES_FILE);
        if (!file.is_open()) return;
        tradeHistory.clear();
        string line; getline(file, line); // skip header
        // Detect old format (no username column) vs new format
        bool hasUsername = (line.find("username") != string::npos);
        while (getline(file, line)) {
            if (line.empty()) continue;
            // Trim \r and trailing spaces from line
            while (!line.empty() && (line.back()=='\r'||line.back()==' '||line.back()=='\t')) line.pop_back();
            stringstream ss(line);
            Trade t; string qty, price, total;
            if (hasUsername) {
                string rowUser;
                getline(ss,rowUser,',');
                // Trim whitespace/\r from rowUser before comparing
                while (!rowUser.empty() && (rowUser.back()=='\r'||rowUser.back()==' ')) rowUser.pop_back();
                while (!rowUser.empty() && (rowUser.front()==' ')) rowUser.erase(rowUser.begin());
                if (rowUser != username) continue; // skip other users' trades
                getline(ss,t.type,',');
            } else {
                getline(ss,t.type,',');
            }
            getline(ss,t.symbol,',');
            getline(ss,qty,',');    getline(ss,price,',');
            getline(ss,total,','); getline(ss,t.time);
            if (t.type.empty()||t.symbol.empty()) continue;
            try { t.quantity=stoi(qty); t.price=stod(price); t.total=stod(total); }
            catch(...) { continue; }
            tradeHistory.push_back(t);
        }
        file.close();
    }

    // Reloads balance + holdings + trades from disk every menu loop.
    // Web changes (buy/sell on localhost) appear in terminal instantly.
    void reloadFromFile() {
        if (username.empty()) return;
        ifstream file(userFilePath());
        if (!file.is_open()) return;
        ostringstream ss; ss << file.rdbuf(); file.close();
        string c = ss.str();
        balance = jsonGetNumber(c, "balance");
        holdings.clear(); avgPrice.clear();
        size_t pp = c.find("\"portfolio\"");
        if (pp != string::npos) {
            pp = c.find('[', pp);
            if (pp != string::npos) { pp++;
                while (pp < c.size()) {
                    size_t is = c.find('{', pp); if (is == string::npos) break;
                    int d=0; size_t ie=is;
                    for (size_t ii=is; ii<c.size(); ii++) {
                        if (c[ii]=='{') d++; else if (c[ii]=='}') { d--; if(d==0){ie=ii;break;} }
                    }
                    string item   = c.substr(is, ie-is+1);
                    string ticker = jsonGetString(item, "ticker");
                    int    qty    = (int)jsonGetNumber(item, "quantity");
                    double avg    = jsonGetNumber(item, "avgBuyPrice");
                    if (!ticker.empty()) { holdings[ticker]=qty; avgPrice[ticker]=avg; }
                    pp = ie+1;
                }
            }
        }
        loadTradeHistory();
    }

    bool buyStock(const Stock& stock, int quantity) {
        double priceINR = stock.price * INR_RATE;
        double cost     = priceINR * quantity;
        if (quantity <= 0 || cost > balance) return false;
        balance -= cost;
        int    oldQty = holdings[stock.symbol];
        double oldAvg = avgPrice.count(stock.symbol) ? avgPrice[stock.symbol] : priceINR;
        int    newQty = oldQty + quantity;
        avgPrice[stock.symbol] = (oldAvg*oldQty + priceINR*quantity) / newQty;
        holdings[stock.symbol] = newQty;
        Trade t; t.symbol=stock.symbol; t.type="BUY"; t.quantity=quantity;
        t.price=priceINR; t.total=cost; t.time=getCurrentTimeString();
        tradeHistory.push_back(t);
        appendTradeToFile(t);
        saveUser();     // save to users/username.json — website refresh pe dikhe
        return true;
    }

    bool sellStock(const Stock& stock, int quantity) {
        auto it = holdings.find(stock.symbol);
        if (quantity<=0 || it==holdings.end() || it->second<quantity) return false;
        double priceINR = stock.price * INR_RATE;
        double revenue  = priceINR * quantity;
        balance += revenue;
        it->second -= quantity;
        if (it->second == 0) holdings.erase(it);
        Trade t; t.symbol=stock.symbol; t.type="SELL"; t.quantity=quantity;
        t.price=priceINR; t.total=revenue; t.time=getCurrentTimeString();
        tradeHistory.push_back(t);
        appendTradeToFile(t);
        saveUser();     // save to users/username.json — website refresh pe dikhe
        return true;
    }

    double getPortfolioValue(const vector<Stock>& stocks) const {
        double total = balance;
        for (const auto& h : holdings)
            for (const auto& s : stocks)
                if (s.symbol == h.first) { total += h.second * s.price * INR_RATE; break; }
        return total;
    }

    void withdrawMoney(double amount) {
        balance -= amount;
        saveUser();
    }

    void addMoney(double amount) {
        balance += amount;
        saveUser();
    }
};

// ================= MARKET =================
class Market {
private:
    vector<Stock> stocks;

    void loadDefaultStocks() {
        // Default prices — used if stock_data.csv not found
        stocks.clear();
        stocks.push_back(Stock("AAPL",  "Apple Inc.",      175.25));
        stocks.push_back(Stock("GOOGL", "Google Inc.",     138.75));
        stocks.push_back(Stock("MSFT",  "Microsoft Corp.", 330.45));
        stocks.push_back(Stock("TSLA",  "Tesla Inc.",      210.30));
        stocks.push_back(Stock("AMZN",  "Amazon Inc.",     145.80));
        stocks.push_back(Stock("NVDA",  "NVIDIA Corp.",    480.90));
        stocks.push_back(Stock("META",  "Meta Platforms",  310.25));
        stocks.push_back(Stock("NFLX",  "Netflix Inc.",    485.60));
        stocks.push_back(Stock("AMD",   "AMD Inc.",        122.35));
        stocks.push_back(Stock("INTC",  "Intel Corp.",      44.80));
    }
public:
    Market() {
        loadStocksFromFile();
    }

    void loadStocksFromFile() {
    stocks.clear();

    ifstream file(STOCKS_FILE);
    if (!file.is_open()) {
        cout << "Could not open file: " << STOCKS_FILE << endl;
        loadDefaultStocks();
        return;
    }

    string line;

    // header read
    if (!getline(file, line)) {
        file.close();
        loadDefaultStocks();
        return;
    }

    while (getline(file, line)) {
        if (line.empty()) {
            continue;
        }

        stringstream ss(line);
        string symbol, name, priceStr;

        getline(ss, symbol, ',');
        getline(ss, name, ',');
        getline(ss, priceStr, ',');

        if (symbol.empty() || name.empty() || priceStr.empty()) continue;

        try {
            double price = stod(priceStr);
            stocks.push_back(Stock(symbol, name, price));
        } catch (...) {
            continue;
        }
    }

    file.close();

    if (stocks.empty()) {
        loadDefaultStocks();
    }
}

    void updatePrices() {
        for (auto& stock : stocks) {
            stock.updatePrice();
        }
        saveStocksToCSV();
    }

    // Writes live prices to stock_data.csv — server.exe reads this
    void saveStocksToCSV() {
        ofstream file(STOCKS_FILE);
        if (!file.is_open()) return;
        file << "symbol,name,price,change,changePercent,volume\n";
        for (const auto& s : stocks) {
            file << s.symbol << "," << s.name << ","
                 << fixed << setprecision(4) << s.price << ","
                 << s.change << "," << s.changePercent << ","
                 << s.volume << "\n";
        }
    }

    void displayMarket() const {
        CYAN;
        cout << "\n";
        printDivider(114);
        cout << setw(66) << right << "LIVE MARKET DATA" << "\n";
        printDivider(114);
        RESET;

        cout << left
             << setw(14) << "SYMBOL"
             << setw(30) << "COMPANY"
             << setw(16) << "PRICE"
             << setw(14) << "CHANGE"
             << setw(12) << "%CHANGE"
             << "TREND" << "\n";

        cout << string(114, '-') << "\n";

        for (const auto& stock : stocks) {
            WHITE;
            cout << left
                 << setw(14) << stock.symbol
                 << setw(30) << stock.name.substr(0, 29);

            CYAN;
            cout << setw(16) << formatMoney(stock.price * INR_RATE);

            ostringstream changeStream, percentStream;
            changeStream << fixed << setprecision(2) << stock.change;
            percentStream << fixed << setprecision(2) << stock.changePercent;

            if (stock.change > 0) {
                GREEN;
            } else if (stock.change < 0) {
                RED;
            } else {
                YELLOW;
            }

            cout << setw(14) << changeStream.str()
                 << setw(12) << percentStream.str()
                 << makeGraphBar(stock.changePercent);

            RESET;
            cout << "\n";
        }
    }

    Stock* findStock(const string& symbol) {
        for (auto& stock : stocks) {
            if (stock.symbol == symbol) {
                return &stock;
            }
        }
        return nullptr;
    }

    const vector<Stock>& getStocks() const {
        return stocks;
    }
};

// ================= UI FUNCTIONS =================
void showRecentActivity(const Portfolio& portfolio, int count = 5) {
    const auto& history = portfolio.getHistory();

    CYAN;
    cout << "\nRECENT ACTIVITY\n";
    cout << string(78, '-') << "\n";
    RESET;

    if (history.empty()) {
        YELLOW;
        cout << "No trades yet.\n";
        RESET;
        return;
    }

    int start = max(0, static_cast<int>(history.size()) - count);

    cout << left
         << setw(10) << "TYPE"
         << setw(12) << "SYMBOL"
         << setw(10) << "QTY"
         << setw(16) << "PRICE"
         << setw(16) << "TOTAL"
         << "TIME" << "\n";

    cout << string(78, '-') << "\n";

    for (int i = start; i < static_cast<int>(history.size()); i++) {
        const auto& trade = history[i];
        if (trade.type == "BUY") {
            GREEN;
        } 
        else {
            RED;
        }

        cout << left
             << setw(10) << trade.type
             << setw(12) << trade.symbol
             << setw(10) << trade.quantity
             << setw(16) << formatMoney(trade.price)
             << setw(16) << formatMoney(trade.total)
             << trade.time << "\n";
        RESET;
    }
}

void displayMainMenu(const Portfolio& portfolio, const Market& market) {
    double portfolioValue = portfolio.getPortfolioValue(market.getStocks());
    double profitLoss = portfolioValue - portfolio.getInitialBalance();

    BLUE;
    cout << "\n";
    printDivider(78);
    cout << setw(50) << right << "INVESTOPEDIA" << "\n";
    printDivider(78);
    RESET;

    cout << "Cash Balance    : " << formatMoney(portfolio.getBalance()) << "\n";
    cout << "Portfolio Value : " << formatMoney(portfolioValue) << "\n";
    cout << "Profit / Loss   : ";

    if (profitLoss >= 0) {
        GREEN;
        cout << formatSignedMoney(profitLoss) << "\n";
    } else {
        RED;
        cout << formatSignedMoney(profitLoss) << "\n";
    }
    RESET;

    cout << "\nMENU\n";
    cout << "1. View Market\n";
    cout << "2. View Portfolio\n";
    cout << "3. Buy Stocks\n";
    cout << "4. Sell Stocks\n";
    cout << "5. Trade History\n";
    cout << "6. Market Analysis\n";
    cout << "7. View Stock Graph\n";
    cout << "8. Withdraw Money\n";
    cout << "9. Add Money\n";
    cout << "10. Exit\n";

    showRecentActivity(portfolio, 5);
}

void displayPortfolio(const Portfolio& portfolio, const Market& market) {
    const auto& holdings = portfolio.getHoldings();
    const auto& stocks = market.getStocks();
    double portfolioValue = portfolio.getPortfolioValue(stocks);

    CYAN;
    cout << "\n";
    printDivider(78);
    cout << setw(45) << right << "MY PORTFOLIO" << "\n";
    printDivider(78);
    RESET;

    cout << "Cash Balance    : " << formatMoney(portfolio.getBalance()) << "\n";
    cout << "Portfolio Value : " << formatMoney(portfolioValue) << "\n\n";

    if (holdings.empty()) {
        YELLOW;
        cout << "You do not own any stocks yet.\n";
        RESET;
        return;
    }

    cout << left
         << setw(14) << "SYMBOL"
         << setw(12) << "SHARES"
         << setw(18) << "PRICE"
         << setw(18) << "TOTAL VALUE" << "\n";

    cout << string(62, '-') << "\n";

    for (const auto& holding : holdings) {
        for (const auto& stock : stocks) {
            if (stock.symbol == holding.first) {
                double totalValue = holding.second * stock.price * INR_RATE;

                cout << left
                     << setw(14) << holding.first
                     << setw(12) << holding.second
                     << setw(18) << formatMoney(stock.price * INR_RATE)
                     << setw(18) << formatMoney(totalValue) << "\n";
                break;
            }
        }
    }
}

void buyStockMenu(Portfolio& portfolio, Market& market) {
    market.displayMarket();

    string symbol;
    int quantity;

    cout << "\nEnter stock symbol: ";
    cin >> symbol;
    toUpperCase(symbol);

    Stock* stock = market.findStock(symbol);
    if (stock == nullptr) {
        RED;
        cout << "Stock not found.\n";
        RESET;
        return;
    }

    cout << "Selected stock : " << stock->name << "\n";
    cout << "Current price  : " << formatMoney(stock->price * INR_RATE) << "\n";
    cout << "Enter quantity : ";
    cin >> quantity;

    if (!cin || quantity <= 0) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        RED;
        cout << "Invalid quantity.\n";
        RESET;
        return;
    }

    double totalCost = stock->price * INR_RATE * quantity;
    cout << "Total cost     : " << formatMoney(totalCost) << "\n";

    if (portfolio.buyStock(*stock, quantity)) {
        GREEN;
        cout << "Purchase successful.\n";
        RESET;
    } else {
        RED;
        cout << "Not enough balance.\n";
        RESET;
    }
}

void sellStockMenu(Portfolio& portfolio, Market& market) {
    const auto& holdings = portfolio.getHoldings();

    if (holdings.empty()) {
        YELLOW;
        cout << "You do not own any stocks yet.\n";
        RESET;
        return;
    }

    string symbol;
    int quantity;

    cout << "\nEnter stock symbol: ";
    cin >> symbol;
    toUpperCase(symbol);

    Stock* stock = market.findStock(symbol);
    if (stock == nullptr) {
        RED;
        cout << "Stock not found.\n";
        RESET;
        return;
    }

    auto it = holdings.find(symbol);
    if (it == holdings.end()) {
        RED;
        cout << "You do not own this stock.\n";
        RESET;
        return;
    }

    cout << "You own        : " << it->second << " shares\n";
    cout << "Current price  : " << formatMoney(stock->price * INR_RATE) << "\n";
    cout << "Enter quantity : ";
    cin >> quantity;

    if (!cin || quantity <= 0) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        RED;
        cout << "Invalid quantity.\n";
        RESET;
        return;
    }

    if (portfolio.sellStock(*stock, quantity)) {
        GREEN;
        cout << "Sell successful.\n";
        cout << "Amount received: " << formatMoney(stock->price * INR_RATE * quantity) << "\n";
        RESET;
    } else {
        RED;
        cout << "You do not have enough shares.\n";
        RESET;
    }
}

void showTradeHistory(const Portfolio& portfolio) {
    const auto& history = portfolio.getHistory();

    CYAN;
    cout << "\n";
    printDivider(92);
    cout << setw(52) << right << "TRADE HISTORY" << "\n";
    printDivider(92);
    RESET;

    if (history.empty()) {
        YELLOW;
        cout << "No trades yet.\n";
        RESET;
        return;
    }

    int total = static_cast<int>(history.size());
    int show  = min(5, total);
    int start = total - show;

    YELLOW;
    cout << "Showing last " << show << " of " << total << " total trades.\n\n";
    RESET;

    cout << left
         << setw(10) << "TYPE"
         << setw(12) << "SYMBOL"
         << setw(10) << "QTY"
         << setw(16) << "PRICE"
         << setw(16) << "TOTAL"
         << "TIME" << "\n";

    cout << string(92, '-') << "\n";

    for (int i = start; i < total; i++) {
        const auto& trade = history[i];
        if (trade.type == "BUY") {
            GREEN;
        } else {
            RED;
        }

        cout << left
             << setw(10) << trade.type
             << setw(12) << trade.symbol
             << setw(10) << trade.quantity
             << setw(16) << formatMoney(trade.price)
             << setw(16) << formatMoney(trade.total)
             << trade.time << "\n";
        RESET;
    }
    cin.ignore(numeric_limits<streamsize>::max(), '\n');
}

void showMarketAnalysis(const Market& market) {
    const auto& stocks = market.getStocks();

    if (stocks.empty()) {
        YELLOW;
        cout << "No stocks loaded.\n";
        RESET;
        return;
    }

    int gainers = 0;
    int losers = 0;
    double totalChange = 0.0;

    vector<Stock> sorted = stocks;

    for (const auto& stock : stocks) {
        totalChange += stock.changePercent;
        if (stock.changePercent > 0) {
            gainers++;
        } else if (stock.changePercent < 0) {
            losers++;
        }
    }

    double avgChange = totalChange / stocks.size();

    CYAN;
    cout << "\n";
    printDivider(78);
    cout << setw(47) << right << "MARKET ANALYSIS" << "\n";
    printDivider(78);
    RESET;
    

    cout << "Total Stocks : " << stocks.size() << "\n";
    cout << "Gainers      : " << gainers << "\n";
    cout << "Losers       : " << losers << "\n";
    cout << "Avg Change   : " << fixed << setprecision(2) << avgChange << "%\n\n";

    sort(sorted.begin(), sorted.end(), [](const Stock& a, const Stock& b) {
        return a.changePercent > b.changePercent;
    });

    GREEN;
    cout << "Top 3 Gainers:\n";
    RESET;
    for (int i = 0; i < min(3, static_cast<int>(sorted.size())); i++) {
        GREEN;
        cout << sorted[i].symbol << " -> "
             << fixed << setprecision(2) << sorted[i].changePercent
             << "%  " << makeGraphBar(sorted[i].changePercent) << "\n";
        RESET;
    }

    sort(sorted.begin(), sorted.end(), [](const Stock& a, const Stock& b) {
        return a.changePercent < b.changePercent;
    });

    RED;
    cout << "\nTop 3 Losers:\n";
    RESET;
    for (int i = 0; i < min(3, static_cast<int>(sorted.size())); i++) {
        RED;
        cout << sorted[i].symbol << " -> "
             << fixed << setprecision(2) << sorted[i].changePercent
             << "%  " << makeGraphBar(sorted[i].changePercent) << "\n";
        RESET;
    }
}

void showStockGraph(Market& market) {
    string symbol;
    cout << "\nEnter stock symbol for graph: ";
    cin >> symbol;
    toUpperCase(symbol);

    Stock* stock = market.findStock(symbol);
    if (stock == nullptr) {
        RED;
        cout << "Stock not found.\n";
        RESET;
        return;
    }

    vector<double> prices;
    double simulatedPrice = stock->price * INR_RATE;  // start in INR

    for (int i = 0; i < 24; i++) {
        double percentMove = ((rand() % 160) - 80) / 1000.0;
        simulatedPrice += simulatedPrice * percentMove;

        if (simulatedPrice < 1.0) {
            simulatedPrice = 1.0;
        }

        prices.push_back(simulatedPrice);
    }

    double maxPrice = *max_element(prices.begin(), prices.end());
    double minPrice = *min_element(prices.begin(), prices.end());
    double range = maxPrice - minPrice;

    if (range < 0.01) {
        range = 0.01;
    }

    const int chartHeight = 12;
    const int chartWidth = static_cast<int>(prices.size());

    vector<string> canvas(chartHeight, string(chartWidth, ' '));

    for (int i = 0; i < chartWidth; i++) {
        int y = static_cast<int>(round(((prices[i] - minPrice) / range) * (chartHeight - 1)));
        y = (chartHeight - 1) - y;

        if (y < 0) y = 0;
        if (y >= chartHeight) y = chartHeight - 1;

        canvas[y][i] = '*';

        if (i > 0) {
            int prevY = static_cast<int>(round(((prices[i - 1] - minPrice) / range) * (chartHeight - 1)));
            prevY = (chartHeight - 1) - prevY;

            if (prevY < 0) prevY = 0;
            if (prevY >= chartHeight) prevY = chartHeight - 1;

            if (prevY == y) {
                for (int j = min(i - 1, i); j <= max(i - 1, i); j++) {
                    canvas[y][j] = '-';
                }
                canvas[y][i] = '*';
            } else {
                int startY = min(prevY, y);
                int endY = max(prevY, y);
                for (int row = startY; row <= endY; row++) {
                    if (canvas[row][i] == ' ') {
                        canvas[row][i] = '|';
                    }
                }
                canvas[y][i] = '*';
            }
        }
    }

    CYAN;
    cout << "\n";
    printDivider(90);
    cout << "PRICE TREND GRAPH - " << stock->symbol << " (" << stock->name << ")\n";
    printDivider(90);
    RESET;

    cout << "Current Market Price : " << formatMoney(stock->price * INR_RATE) << "\n";
    cout << "Highest Price        : " << formatMoney(maxPrice) << "\n";
    cout << "Lowest Price         : " << formatMoney(minPrice) << "\n\n";

    for (int row = 0; row < chartHeight; row++) {
        double labelValue = maxPrice - ((range / (chartHeight - 1)) * row);

        WHITE;
        cout << setw(12) << fixed << setprecision(2) << labelValue << " | ";

        for (int col = 0; col < chartWidth; col++) {
            if (canvas[row][col] == '*') {
                if (col == 0 || prices[col] >= prices[max(0, col - 1)]) {
                    GREEN;
                } else {
                    RED;
                }
                cout << "*";
            } else if (canvas[row][col] == '-') {
                CYAN;
                cout << "-";
            } else if (canvas[row][col] == '|') {
                CYAN;
                cout << "|";
            } else {
                cout << " ";
            }
            RESET;
        }
        cout << "\n";
    }

    WHITE;
    cout << string(15, ' ') << string(chartWidth + 2, '-') << "\n";
    cout << string(15, ' ') << "1";
    for (int i = 1; i < chartWidth - 1; i++) {
        cout << " ";
    }
    cout << chartWidth << "\n";
    RESET;

    cout << "\nRecent simulated prices:\n";
    for (size_t i = 0; i < prices.size(); i++) {
        double diff = (i == 0) ? 0.0 : prices[i] - prices[i - 1];

        if (diff >= 0) {
            GREEN;
        } else {
            RED;
        }

        cout << setw(2) << (i + 1) << ". "
             << setw(14) << formatMoney(prices[i])
             << "  Move: " << formatSignedNumber(diff) << "\n";
        RESET;
    }
}

// ================= MAIN =================
int main() {
    srand(static_cast<unsigned int>(time(nullptr)));

    Market market;
    Portfolio portfolio;

    showLoading("Starting platform");
    market.updatePrices();

    // ===== LOGIN SCREEN =====
    while (true) {
        CYAN;
        cout << "\n";
        printDivider(78);
        cout << setw(48) << right << "INVESTOPEDIA\n";
        printDivider(78);
        RESET;
        cout << "1. Login\n";
        cout << "2. Exit\n";
        cout << "\nEnter choice: ";

        int loginChoice;
        if (!(cin >> loginChoice)) {
            cin.clear();
            cin.ignore(numeric_limits<streamsize>::max(), '\n');
            continue;
        }
        cin.ignore(numeric_limits<streamsize>::max(), '\n');

        if (loginChoice == 2) {
            cout << "Goodbye!\n";
            return 0;
        }

        if (loginChoice == 1) {
            string uname, pass;
            cout << "Username: "; getline(cin, uname);
            cout << "Password: "; getline(cin, pass);

            if (portfolio.login(uname, pass)) {
                GREEN;
                cout << "\nWelcome, " << portfolio.getName() << "!\n";
                RESET;
                break;  // login successful — go to main menu
            } else {
                RED;
                cout << "Login failed. Try again.\n";
                RESET;
            }
        }
    }

    // ===== MAIN MENU =====
    while (true) {
        portfolio.reloadFromFile();   // sync web + terminal changes
        market.updatePrices();
        displayMainMenu(portfolio, market);

        int choice;
        cout << "\nEnter your choice: ";

        if (!(cin >> choice)) {
            cin.clear();
            cin.ignore(numeric_limits<streamsize>::max(), '\n');
            RED;
            cout << "Invalid input. Please enter a number from 1 to 8.\n";
            RESET;
            sleepMilliseconds(1000);
            continue;
        }

        switch (choice) {
        case 1:
            market.displayMarket();
            break;
        case 2:
            displayPortfolio(portfolio, market);
            break;
        case 3:
            buyStockMenu(portfolio, market);
            break;
        case 4:
            sellStockMenu(portfolio, market);
            break;
        case 5:
            showTradeHistory(portfolio);
            break;
        case 6:
            showMarketAnalysis(market);
            break;
        case 7:
            showStockGraph(market);
            break;

        case 8: {
            // WITHDRAW MONEY — balance mein se paisa nikalo
            cout << "\nCurrent Balance : " << formatMoney(portfolio.getBalance()) << "\n";
            cout << "Enter amount to withdraw: Rs. ";
            double amount;
            if (!(cin >> amount) || amount <= 0) {
                cin.clear(); cin.ignore(numeric_limits<streamsize>::max(), '\n');
                RED; cout << "Invalid amount.\n"; RESET; break;
            }
            cin.ignore(numeric_limits<streamsize>::max(), '\n');
            if (amount > portfolio.getBalance()) {
                RED; cout << "Insufficient balance. You have " << formatMoney(portfolio.getBalance()) << "\n"; RESET; break;
            }
            portfolio.withdrawMoney(amount);
            GREEN; cout << "Withdrawn: " << formatMoney(amount) << "\n";
            cout << "New Balance: " << formatMoney(portfolio.getBalance()) << "\n"; RESET;
            break;
        }

        case 9: {
            // ADD MONEY — balance mein paisa daalo
            cout << "\nCurrent Balance : " << formatMoney(portfolio.getBalance()) << "\n";
            cout << "Enter amount to add: Rs. ";
            double amount;
            if (!(cin >> amount) || amount <= 0) {
                cin.clear(); cin.ignore(numeric_limits<streamsize>::max(), '\n');
                RED; cout << "Invalid amount.\n"; RESET; break;
            }
            cin.ignore(numeric_limits<streamsize>::max(), '\n');
            portfolio.addMoney(amount);
            GREEN; cout << "Added: " << formatMoney(amount) << "\n";
            cout << "New Balance: " << formatMoney(portfolio.getBalance()) << "\n"; RESET;
            break;
        }

        case 10: {
            double finalValue  = portfolio.getPortfolioValue(market.getStocks());
            double finalProfit = finalValue - portfolio.getInitialBalance();
            CYAN;
            cout << "\nThanks for using Investopedia, " << portfolio.getName() << "!\n";
            RESET;
            cout << "Final Portfolio Value : " << formatMoney(finalValue) << "\n";
            if (finalProfit >= 0) { GREEN; cout << "Total Profit : " << formatMoney(finalProfit) << "\n"; }
            else                  { RED;   cout << "Total Loss   : " << formatMoney(finalProfit) << "\n"; }
            RESET;
            return 0;
        }
        default:
            RED;
            cout << "Invalid choice. Please select from 1 to 10.\n";
            RESET;
        }
        cout << "\n";
        printDivider(78, '-');
    }
    return 0;
}
//g++ -std=c++14 -O2 -o stockmarket.exe stockmarket.cpp
./stockmarket.exe
