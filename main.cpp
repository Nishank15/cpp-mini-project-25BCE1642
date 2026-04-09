/*
 * ============================================================
 *  Employee Payroll System — Salary Slip Generator
 *  Language  : C++ (Emscripten / WebAssembly compatible)
 *  Author    : Academic Submission
 *
 *  Compile with Emscripten:
 *    em++ main.cpp -o payroll.js \
 *        -s MODULARIZE=0 \
 *        -s EXPORTED_FUNCTIONS='["_init","_processInput","_main"]' \
 *        -s EXPORTED_RUNTIME_METHODS='["ccall","cwrap","UTF8ToString"]' \
 *        -s NO_EXIT_RUNTIME=1 \
 *        -s ALLOW_MEMORY_GROWTH=1 \
 *        -s FORCE_FILESYSTEM=1 \
 *        --bind
 *
 *  For a standalone native test (no WASM):
 *    g++ -std=c++17 main.cpp -o payroll && ./payroll
 * ============================================================
 *
 *  TAX SLAB (applied on Gross Salary):
 *  ─────────────────────────────────────────────────────────
 *  Gross ≤  20,000          →   0%  (exempt)
 *  20,001 – 50,000          →  10%  on amount > 20,000
 *  50,001 – 1,00,000        →  15%  on amount > 50,000
 *                              + ₹3,000 carried from slab 2
 *  > 1,00,000               →  20%  on amount > 1,00,000
 *                              + ₹10,500 carried from slab 3
 *  ─────────────────────────────────────────────────────────
 *  OT Rate : Rs.200 per hour
 * ============================================================
 */

#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <string>
#include <iomanip>
#include <stdexcept>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

// ─── Constants ───────────────────────────────────────────────
const double      OT_RATE  = 200.0;
const std::string DB_FILE  = "/payroll.dat"; // MEMFS path under Emscripten

// ════════════════════════════════════════════════════════════
//  CLASS : Employee
//  Stores employee data (private) and computes salary figures.
// ════════════════════════════════════════════════════════════
class Employee {
private:
    std::string empID;
    std::string name;
    double      basicPay;
    double      otHours;

    // Tax slab — pure static helper, no side effects
    static double computeTax(double gross) {
        if (gross <= 20000.0)  return 0.0;
        if (gross <= 50000.0)  return (gross - 20000.0) * 0.10;
        if (gross <= 100000.0) return 3000.0  + (gross - 50000.0)  * 0.15;
        return                        10500.0 + (gross - 100000.0) * 0.20;
    }

public:
    // Constructors
    Employee() : basicPay(0.0), otHours(0.0) {}

    Employee(const std::string& id,
             const std::string& nm,
             double bp, double ot)
        : empID(id), name(nm), basicPay(bp), otHours(ot) {}

    // Getters (proper encapsulation)
    std::string getID()       const { return empID;   }
    std::string getName()     const { return name;    }
    double      getBasicPay() const { return basicPay; }
    double      getOTHours()  const { return otHours;  }

    // Derived salary values
    double getGrossSalary() const { return basicPay + otHours * OT_RATE; }
    double getTax()         const { return computeTax(getGrossSalary()); }
    double getNetSalary()   const { return getGrossSalary() - getTax();  }

    // Setter with validation
    bool setOTHours(double ot) {
        if (ot < 0.0) return false;
        otHours = ot;
        return true;
    }

    // Serialise to pipe-delimited string for file storage
    std::string serialise() const {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2)
            << empID << "|" << name << "|" << basicPay << "|" << otHours;
        return oss.str();
    }

    // Deserialise from pipe-delimited string
    static Employee deserialise(const std::string& line) {
        std::istringstream iss(line);
        std::string id, nm, bp_s, ot_s;
        std::getline(iss, id,   '|');
        std::getline(iss, nm,   '|');
        std::getline(iss, bp_s, '|');
        std::getline(iss, ot_s, '|');
        return Employee(id, nm, std::stod(bp_s), std::stod(ot_s));
    }

    // Generate a formatted salary slip string
    std::string payslip() const {
        std::ostringstream o;
        o << "\n";
        o << "  +------------------------------------------+\n";
        o << "  |        EMPLOYEE SALARY SLIP              |\n";
        o << "  +------------------------------------------+\n";
        o << "  | EmpID     : " << std::left << std::setw(29) << empID    << "|\n";
        o << "  | Name      : " << std::setw(29) << name                  << "|\n";
        o << "  +------------------------------------------+\n";
        o << "  | Basic Pay : Rs." << std::right << std::fixed
          << std::setprecision(2) << std::setw(10) << basicPay
          << std::left << std::setw(14) << " "                            << "|\n";
        o << "  | OT Hours  :   " << std::right << std::setw(10) << otHours
          << std::left << std::setw(14) << " "                            << "|\n";
        o << "  | OT Amt    : Rs." << std::right << std::setw(10) << (otHours*OT_RATE)
          << std::left << std::setw(14) << " "                            << "|\n";
        o << "  +------------------------------------------+\n";
        o << "  | Gross Sal : Rs." << std::right << std::setw(10) << getGrossSalary()
          << std::left << std::setw(14) << " "                            << "|\n";
        o << "  | Tax Ded.  : Rs." << std::right << std::setw(10) << getTax()
          << std::left << std::setw(14) << " "                            << "|\n";
        o << "  +------------------------------------------+\n";
        o << "  | NET SAL   : Rs." << std::right << std::setw(10) << getNetSalary()
          << std::left << std::setw(14) << " "                            << "|\n";
        o << "  +------------------------------------------+\n";
        return o.str();
    }
};

// ════════════════════════════════════════════════════════════
//  CLASS : PayrollSystem
//  Manages employees via a vector, handles file I/O,
//  and exposes all system operations.
// ════════════════════════════════════════════════════════════
class PayrollSystem {
private:
    std::vector<Employee> employees;

    // Persist all employees to DB_FILE
    void saveToFile() const {
        std::ofstream ofs(DB_FILE);
        for (const auto& e : employees)
            ofs << e.serialise() << "\n";
    }

    // Load employees from DB_FILE on startup
    void loadFromFile() {
        employees.clear();
        std::ifstream ifs(DB_FILE);
        if (!ifs) return;
        std::string line;
        while (std::getline(ifs, line)) {
            if (!line.empty()) {
                try { employees.push_back(Employee::deserialise(line)); }
                catch (...) { /* skip corrupt lines */ }
            }
        }
    }

    // Linear search by EmpID; returns -1 if not found
    int findIndex(const std::string& id) const {
        for (int i = 0; i < (int)employees.size(); ++i)
            if (employees[i].getID() == id) return i;
        return -1;
    }

public:
    PayrollSystem() { loadFromFile(); }

    // Operation 1: Add a new employee
    std::string addEmployee(const std::string& id,
                            const std::string& nm,
                            double bp, double ot) {
        if (bp < 0.0 || ot < 0.0)
            return "  [ERROR] Basic pay and OT hours must be non-negative.\n";
        if (findIndex(id) != -1)
            return "  [ERROR] EmpID '" + id + "' already exists.\n";
        employees.emplace_back(id, nm, bp, ot);
        saveToFile();
        return "  [OK] Employee '" + nm + "' (ID: " + id + ") added successfully.\n";
    }

    // Operation 2: Update overtime hours for an employee
    std::string updateOT(const std::string& id, double ot) {
        if (ot < 0.0) return "  [ERROR] OT hours must be non-negative.\n";
        int idx = findIndex(id);
        if (idx == -1) return "  [ERROR] EmpID '" + id + "' not found.\n";
        employees[idx].setOTHours(ot);
        saveToFile();
        return "  [OK] OT hours updated for " + employees[idx].getName() + ".\n";
    }

    // Operation 3: Generate payslip for a given EmpID
    std::string generatePayslip(const std::string& id) const {
        int idx = findIndex(id);
        if (idx == -1) return "  [ERROR] EmpID '" + id + "' not found.\n";
        return employees[idx].payslip();
    }

    // Report 1: Total net salary payout for all employees
    std::string totalPayout() const {
        if (employees.empty()) return "  [INFO] No employees on record.\n";
        double total = 0.0;
        std::ostringstream o;
        o << "\n  +-----------------------------------------+\n";
        o << "  |       TOTAL SALARY PAYOUT REPORT        |\n";
        o << "  +-----------------------------------------+\n";
        o << "  " << std::left << std::setw(10) << "EmpID"
          << std::setw(18) << "Name"
          << std::right << std::setw(14) << "Net Salary" << "\n";
        o << "  " << std::string(42, '-') << "\n";
        for (const auto& e : employees) {
            o << "  " << std::left << std::setw(10) << e.getID()
              << std::setw(18) << e.getName()
              << std::right << std::setw(12) << std::fixed
              << std::setprecision(2) << e.getNetSalary() << "\n";
            total += e.getNetSalary();
        }
        o << "  " << std::string(42, '-') << "\n";
        o << "  GRAND TOTAL : Rs." << std::fixed
          << std::setprecision(2) << total << "\n";
        o << "  +-----------------------------------------+\n";
        return o.str();
    }

    // Report 2: Employee with the highest net salary
    std::string highestPaid() const {
        if (employees.empty()) return "  [INFO] No employees on record.\n";
        const Employee* best = &employees[0];
        for (const auto& e : employees)
            if (e.getNetSalary() > best->getNetSalary()) best = &e;
        std::ostringstream o;
        o << "\n  [REPORT] Highest Paid Employee\n";
        o << "  " << std::string(42, '-') << "\n";
        o << "  EmpID      : " << best->getID()      << "\n";
        o << "  Name       : " << best->getName()    << "\n";
        o << "  Net Salary : Rs." << std::fixed
          << std::setprecision(2) << best->getNetSalary() << "\n";
        o << "  " << std::string(42, '-') << "\n";
        return o.str();
    }

    // Returns the main menu as a string
    static std::string menuText() {
        return
            "\n"
            "  +------------------------------------------+\n"
            "  |    EMPLOYEE PAYROLL SYSTEM  v1.0         |\n"
            "  +------------------------------------------+\n"
            "  |  1. Add Employee                         |\n"
            "  |  2. Update OT Hours                      |\n"
            "  |  3. Generate Payslip                     |\n"
            "  |  4. Total Salary Payout Report           |\n"
            "  |  5. Highest Paid Employee                |\n"
            "  |  6. Exit                                 |\n"
            "  +------------------------------------------+\n"
            "  Choice: ";
    }
};

// ════════════════════════════════════════════════════════════
//  Input State Machine
//  Multi-step prompts are managed via an enum state so that
//  each browser input submission advances exactly one step.
// ════════════════════════════════════════════════════════════
enum class State {
    MENU,
    ADD_ID, ADD_NAME, ADD_BP, ADD_OT,
    UPD_ID, UPD_OT,
    PAY_ID,
    EXITED
};

// ── File-scope application state (not global namespace abuse) ─
namespace App {
    PayrollSystem ps;
    State         state   = State::MENU;
    std::string   tmpID, tmpName;
    double        tmpBP = 0.0;
}

// Emit a string to stdout (captured by Emscripten's JS runtime)
static void emit(const std::string& s) {
    std::cout << s << std::flush;
}

// ── Exported: called once when the page loads ────────────────
extern "C" void init() {
    emit("\n  Welcome to the Employee Payroll System!\n");
    emit("  OT Rate: Rs.200/hr\n");
    emit("  Tax Slabs: 0%(<=20k) | 10%(20-50k) | 15%(50-100k) | 20%(>100k)\n");
    emit(PayrollSystem::menuText());
}

// ── Exported: called for every line the user submits ─────────
extern "C" void processInput(const char* raw) {
    std::string line(raw ? raw : "");
    // Trim trailing CR/LF/space
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' '))
        line.pop_back();

    using S = State;

    switch (App::state) {

    /* ---- MAIN MENU ---------------------------------------- */
    case S::MENU: {
        emit(line + "\n");
        int ch = 0;
        try { ch = std::stoi(line); } catch (...) {}
        switch (ch) {
            case 1: App::state = S::ADD_ID;  emit("  Enter EmpID      : "); break;
            case 2: App::state = S::UPD_ID;  emit("  Enter EmpID      : "); break;
            case 3: App::state = S::PAY_ID;  emit("  Enter EmpID      : "); break;
            case 4: emit(App::ps.totalPayout());  emit(PayrollSystem::menuText()); break;
            case 5: emit(App::ps.highestPaid());  emit(PayrollSystem::menuText()); break;
            case 6:
                App::state = S::EXITED;
                emit("\n  Goodbye! All data has been saved.\n");
                break;
            default:
                emit("  [ERROR] Enter a number 1-6.\n");
                emit(PayrollSystem::menuText());
        }
        break;
    }

    /* ---- ADD EMPLOYEE flow --------------------------------- */
    case S::ADD_ID:
        emit(line + "\n");
        if (line.empty()) { emit("  [ERROR] ID cannot be blank.\n  Enter EmpID      : "); break; }
        App::tmpID  = line;
        App::state  = S::ADD_NAME;
        emit("  Enter Name       : ");
        break;

    case S::ADD_NAME:
        emit(line + "\n");
        if (line.empty()) { emit("  [ERROR] Name cannot be blank.\n  Enter Name       : "); break; }
        App::tmpName = line;
        App::state   = S::ADD_BP;
        emit("  Enter Basic Pay  : ");
        break;

    case S::ADD_BP:
        emit(line + "\n");
        try {
            double v = std::stod(line);
            if (v < 0) throw std::invalid_argument("neg");
            App::tmpBP = v;
            App::state = S::ADD_OT;
            emit("  Enter OT Hours   : ");
        } catch (...) {
            emit("  [ERROR] Non-negative number required.\n  Enter Basic Pay  : ");
        }
        break;

    case S::ADD_OT:
        emit(line + "\n");
        try {
            double v = std::stod(line);
            if (v < 0) throw std::invalid_argument("neg");
            emit(App::ps.addEmployee(App::tmpID, App::tmpName, App::tmpBP, v));
            App::state = S::MENU;
            emit(PayrollSystem::menuText());
        } catch (...) {
            emit("  [ERROR] Non-negative number required.\n  Enter OT Hours   : ");
        }
        break;

    /* ---- UPDATE OT flow ------------------------------------ */
    case S::UPD_ID:
        emit(line + "\n");
        App::tmpID = line;
        App::state = S::UPD_OT;
        emit("  New OT Hours     : ");
        break;

    case S::UPD_OT:
        emit(line + "\n");
        try {
            double v = std::stod(line);
            emit(App::ps.updateOT(App::tmpID, v));
        } catch (...) {
            emit("  [ERROR] Enter a valid number.\n");
        }
        App::state = S::MENU;
        emit(PayrollSystem::menuText());
        break;

    /* ---- PAYSLIP flow ------------------------------------- */
    case S::PAY_ID:
        emit(line + "\n");
        emit(App::ps.generatePayslip(line));
        App::state = S::MENU;
        emit(PayrollSystem::menuText());
        break;

    case S::EXITED:
        emit("  System has exited. Refresh the page to restart.\n");
        break;
    }
}

// ── Native (non-WASM) entry point for local testing ─────────
#ifndef __EMSCRIPTEN__
int main() {
    init();
    std::string line;
    while (App::state != State::EXITED && std::getline(std::cin, line))
        processInput(line.c_str());
    return 0;
}
#endif
