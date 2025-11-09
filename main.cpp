#include <iostream>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <chrono>
#include <format>
#include <CL/cl.h>

#include <iomanip>
#include <cfloat>
#include <cmath>

#include <Windows.h>

using namespace std;

string loadKernelSource(const string& path, const string& checks)
{
    ifstream file(path);
    if (!file.is_open())
    {
        throw runtime_error("Cannot open kernel file: " + path);
    }
    ostringstream oss;
    oss << file.rdbuf();

    string result = oss.str();
    string placeholder = "// !CHECKS!";

    size_t pos = result.find(placeholder);
    if (pos == string::npos)
    {
        throw runtime_error("Cannot find placeholder");
    }

    result.replace(pos, placeholder.length(), checks);
    return result;
}

string TimeNow()
{
    using namespace std::chrono;

    // Get current time point
    auto now = system_clock::now();

    // Convert to time_t for calendar time
    auto now_time_t = system_clock::to_time_t(now);

    // Convert to local time (thread-safe)
    std::tm local_tm;
    localtime_s(&local_tm, &now_time_t);

    // Format
    std::ostringstream oss;
    oss << std::put_time(&local_tm, "%Y-%m-%dT%H:%M:%S");

    return oss.str();
}

bool StopRequested = false;

BOOL WINAPI CtrlHandler(DWORD fdwCtrlType)
{
    if (fdwCtrlType == CTRL_C_EVENT)
    {
        cout << " CTRL+C ";
        StopRequested = true;
        return TRUE;
    }
    else
    {
        return FALSE;
    }
}

int main(int argc, char* argv[])
{
    if (!SetConsoleCtrlHandler(CtrlHandler, TRUE))
    {
        cerr << "Failed to set CtrlHandler" << endl;
        return 1;
    }

    string log_file_path = "log.txt";
    string pattern_file_path = "pattern.txt";
    int batch_size = 65536;
    int z = -30000000;
    cl_long curr_seed = 0;

    for (int i = 1; i < argc; i++)
    {
        string arg = argv[i];
        size_t eq = arg.find('=');
        if (eq != string::npos)
        {
            string key = arg.substr(0, eq);
            string value = arg.substr(eq + 1);

            if (key == "log")
            {
                log_file_path = value;
            }
            if (key == "pattern")
            {
                pattern_file_path = value;
            }
            if (key == "batch")
            {
                batch_size = stoi(value);
            }
            if (key == "z")
            {
                z = stoi(value);
            }
            if (key == "seed")
            {
                curr_seed = stoll(value);
            }
        }
    }

    cout << "Parameters:" << endl;
    cout << "\t" << "Log file: " << log_file_path << endl;
    cout << "\t" << "Pattern file: " << pattern_file_path << endl;
    cout << "\t" << "Batch size: " << batch_size << endl;
    cout << "\t" << "Start from Z: " << z << endl;
    cout << "\t" << "Seed: " << curr_seed << endl;

    ofstream logfile(log_file_path, ios::app);
    if (!logfile)
    {
        cerr << "Failed to open log file" << endl;
        return 1;
    }

    ifstream pattern_file(pattern_file_path);
    if (!pattern_file)
    {
        cerr << "Pattern file not found" << endl;
        return 1;
    }

    vector<string> lines;
    string line;
    while (getline(pattern_file, line))
    {
        lines.push_back(line);
    }

    if (lines.size() == 0)
    {
        cerr << "Pattern file has zero lines" << endl;
        return 1;
    }

    int height = lines.size();
    int width = lines[0].length();
    int bedrock = 0;
    for (int i = 0; i < height; i++)
    {
        if (lines[i].length() != width)
        {
            cerr << "Pattern error on line " << (i + 1) << ": length mismatch" << endl;
            return 1;
        }
        for (int j = 0; j < width; j++)
        {
            if (lines[i][j] == 'X')
            {
                bedrock++;
            }
        }
    }

    double pps = pow(60e6, 2) * pow(0.2, bedrock) * pow(0.8, width * height - bedrock);
    cout << "Read pattern size=" << height << "x" << width << " with " << bedrock << " bedrock. Avg patterns/seed = " << pps << endl;

    // generate code
    ostringstream builder;
    for (int i = 0; i < height; i++)
    {
        for (int j = 0; j < width; j++)
        {
            if (lines[i][j] == 'X')
            {
                int dx = width - j - 1;
                int dz = height - i - 1;
                builder << "        if (!IsBedrock(lo, hi, x + " << dx << ", Y_LEVEL, z + " << dz << ")) continue;" << endl;
            }
        }
    }
    for (int i = 0; i < height; i++)
    {
        for (int j = 0; j < width; j++)
        {
            if (lines[i][j] != 'X')
            {
                int dx = width - j - 1;
                int dz = height - i - 1;
                builder << "        if (IsBedrock(lo, hi, x + " << dx << ", Y_LEVEL, z + " << dz << ")) continue;" << endl;
            }
        }
    }

    string ignored;
    cout << "Press <Enter> to continue...";
    cin >> ignored;

    if (StopRequested)
    {
        return 0;
    }

    // 1. Get platform and device
    cl_platform_id platform = nullptr;
    cl_device_id device = nullptr;
    cl_uint nplat = 0;
    cl_int err = clGetPlatformIDs(1, &platform, &nplat);
    if (err != CL_SUCCESS) { cerr << "clGetPlatformIDs failed: " << err << endl; return 1; }

    err = clGetDeviceIDs(platform, CL_DEVICE_TYPE_DEFAULT, 1, &device, nullptr);
    if (err != CL_SUCCESS) { cerr << "clGetDeviceIDs failed: " << err << endl; return 1; }

    // 2. Create context and command queue
    cl_int status = CL_SUCCESS;
    cl_context context = clCreateContext(nullptr, 1, &device, nullptr, nullptr, &status);
    if (status != CL_SUCCESS) { cerr << "clCreateContext failed: " << status << endl; return 1; }

    const cl_queue_properties props[] = { 0 };
    cl_command_queue queue = clCreateCommandQueueWithProperties(context, device, props, &status);
    if (status != CL_SUCCESS) { cerr << "clCreateCommandQueueWithProperties failed: " << status << endl; return 1; }

    // 3. Create program and build
    string sourceStr = loadKernelSource("Search.cl", builder.str());
    const char* src = sourceStr.c_str();
    size_t srclen = sourceStr.size();
    cl_program program = clCreateProgramWithSource(context, 1, &src, &srclen, &status);
    if (status != CL_SUCCESS) { cerr << "clCreateProgramWithSource failed: " << status << endl; return 1; }

    status = clBuildProgram(program, 1, &device, nullptr, nullptr, nullptr);
    if (status != CL_SUCCESS)
    {
        // Print build log
        size_t logSize = 0;
        clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG, 0, nullptr, &logSize);
        string log(logSize, '\0');
        clGetProgramBuildInfo(program, device, CL_PROGRAM_BUILD_LOG, logSize, (void*)log.data(), nullptr);
        std::cerr << "Build failed:\n" << log << endl;
        return 1;
    }

    // 4. Create kernel
    cl_kernel kernel = clCreateKernel(program, "Search", &status);
    if (status != CL_SUCCESS) { cerr << "clCreateKernel failed: " << status << endl; return 1; }

    cl_int max_out = 128;

    cl_mem out_seeds_buf = clCreateBuffer(context, CL_MEM_WRITE_ONLY, max_out * sizeof(cl_long), nullptr, &status);
    if (status != CL_SUCCESS) { cerr << "clCreateBuffer out_seeds_buf failed: " << status << "\n"; return 1; }

    cl_mem out_coord_x_buf = clCreateBuffer(context, CL_MEM_WRITE_ONLY, max_out * sizeof(cl_int), nullptr, &status);
    if (status != CL_SUCCESS) { cerr << "clCreateBuffer out_coord_buf failed: " << status << "\n"; return 1; }

    cl_mem out_coord_z_buf = clCreateBuffer(context, CL_MEM_WRITE_ONLY, max_out * sizeof(cl_int), nullptr, &status);
    if (status != CL_SUCCESS) { cerr << "clCreateBuffer out_coord_buf failed: " << status << "\n"; return 1; }

    cl_mem out_count_buf = clCreateBuffer(context, CL_MEM_READ_WRITE, sizeof(cl_int), nullptr, &status);
    if (status != CL_SUCCESS) { cerr << "clCreateBuffer flag failed: " << status << "\n"; return 1; }

    // 6) Launch loop (chunked scan)
    const size_t globalSize = 1 << 0;
    cl_long current_seed = 0;                 // your initial argument

    // init count = 0
    cl_int zero = 0;
    clEnqueueWriteBuffer(queue, out_count_buf, CL_TRUE, 0, sizeof(int), &zero, 0, nullptr, nullptr);

    // Set static kernel args that don't change
    status = 0;
    status |= clSetKernelArg(kernel, 2, sizeof(cl_mem), &out_seeds_buf);
    status |= clSetKernelArg(kernel, 3, sizeof(cl_mem), &out_coord_x_buf);
    status |= clSetKernelArg(kernel, 4, sizeof(cl_mem), &out_coord_z_buf);
    status |= clSetKernelArg(kernel, 5, sizeof(cl_mem), &out_count_buf);
    status |= clSetKernelArg(kernel, 6, sizeof(int), &max_out);
    if (status != CL_SUCCESS) { std::cerr << "clSetKernelArg static failed: " << status << "\n"; return 1; }

    cl_long result_value = 0;
    cl_int  out_count = 0;

    while (!StopRequested)
    {
        auto clockStart = chrono::high_resolution_clock::now();

        // Arg 0 changes each round: start
        cout << "Scanning seed: " << current_seed << "; Z: [" << z << ".." << (z + batch_size - 1) << "] ... ";

        status = clSetKernelArg(kernel, 0, sizeof(cl_long), &current_seed);
        if (status != CL_SUCCESS) { std::cerr << "clSetKernelArg start failed: " << status << "\n"; return 1; }

        status = clSetKernelArg(kernel, 1, sizeof(int), &z);
        if (status != CL_SUCCESS) { std::cerr << "clSetKernelArg start failed: " << status << "\n"; return 1; }

        int zero_temp = 0;
        cl_event fillEvt = nullptr;
        clEnqueueFillBuffer(
            queue, out_count_buf, &zero_temp, sizeof(zero_temp),
            /*offset*/0, /*size*/sizeof(int),
            0, nullptr, &fillEvt);

        // Launch one chunk
        size_t work_size = batch_size;
        status = clEnqueueNDRangeKernel(queue, kernel, 1, nullptr, &work_size, nullptr, 1, &fillEvt, nullptr);
        if (status != CL_SUCCESS) { std::cerr << "enqueue failed: " << status << "\n"; return 1; }

        clReleaseEvent(fillEvt);

        // Ensure completion before reading flag
        clFinish(queue);

        // Check flag
        status = clEnqueueReadBuffer(queue, out_count_buf, CL_TRUE, 0, sizeof(out_count), &out_count, 0, nullptr, nullptr);
        if (status != CL_SUCCESS) { std::cerr << "read flag failed: " << status << "\n"; return 1; }

        auto clockEnd = chrono::high_resolution_clock::now();
        auto elapsed = chrono::duration_cast<chrono::milliseconds>(clockEnd - clockStart);

        if (out_count > 0)
        {
            cout << "Found " << out_count << " results (" << elapsed.count() << "ms)" << endl;

            cl_long seeds[128];
            cl_int coord_x[128];
            cl_int coord_z[128];

            status = clEnqueueReadBuffer(queue, out_seeds_buf, CL_TRUE, 0, sizeof(cl_long) * 128, seeds, 0, nullptr, nullptr);
            if (status != CL_SUCCESS) { std::cerr << "read value failed: " << status << "\n"; return 1; }

            status = clEnqueueReadBuffer(queue, out_coord_x_buf, CL_TRUE, 0, sizeof(cl_int) * 128, coord_x, 0, nullptr, nullptr);
            if (status != CL_SUCCESS) { std::cerr << "read value failed: " << status << "\n"; return 1; }

            status = clEnqueueReadBuffer(queue, out_coord_z_buf, CL_TRUE, 0, sizeof(cl_int) * 128, coord_z, 0, nullptr, nullptr);
            if (status != CL_SUCCESS) { std::cerr << "read value failed: " << status << "\n"; return 1; }

            for (int i = 0; i < out_count && i < 128; i++)
            {
                logfile << "[" << TimeNow() << "] " << "seed=" << seeds[i] << " x=" << coord_x[i] << " z=" << coord_z[i] << endl;
                logfile.flush();
                cout << "\tseed=" << seeds[i] << " x=" << coord_x[i] << " z=" << coord_z[i] << endl;
            }
        }
        else
        {
            cout << "Nothing found (" << elapsed.count() << "ms)" << endl;
        }

        // Advance to next batch
        z += batch_size;

        if (z > 30000000)
        {
            break;
        }
    }

    logfile.close();

    // 10. Cleanup
    clReleaseMemObject(out_seeds_buf);
    clReleaseMemObject(out_count_buf);
    clReleaseKernel(kernel);
    clReleaseProgram(program);
    clReleaseCommandQueue(queue);
    clReleaseContext(context);

    return 0;
}