import { HttpErrorResponse } from '@angular/common/http';
import { ChangeDetectionStrategy, Component, Input, OnInit, OnDestroy, OnChanges, SimpleChanges } from '@angular/core';
import { FormBuilder, FormGroup, FormControl, Validators } from '@angular/forms';
import { ToastrService } from '@openng/ngx-toastr';
import { forkJoin, startWith, Subject, takeUntil, pairwise, BehaviorSubject, Observable } from 'rxjs';
import { LoadingService } from 'src/app/services/loading.service';
import { SystemApiService } from 'src/app/services/system.service';
import { ActivatedRoute, Router } from '@angular/router';

type Dropdown = {
  name: string;
  value: number;
}[]

const DISPLAY_TIMEOUT_STEPS = [0, 1, 2, 5, 15, 30, 60, 60 * 2, 60 * 4, 60* 8, -1];
const STATS_FREQUENCY_STEPS = [0, 30, 60, 60 * 2, 60 * 6, 60 * 14, 60 * 28, 60 * 60];

@Component({
  changeDetection: ChangeDetectionStrategy.Eager,
  standalone: false,
  selector: 'app-edit',
  templateUrl: './edit.component.html'
})

export class EditComponent implements OnInit, OnDestroy, OnChanges {
  private formSubject = new BehaviorSubject<FormGroup | null>(null);
  public form$: Observable<FormGroup | null> = this.formSubject.asObservable();

  public form!: FormGroup;

  public firmwareUpdateProgress: number | null = null;
  public websiteUpdateProgress: number | null = null;

  public savedChanges: boolean = false;
  public settingsUnlocked: boolean = false;

  @Input() uri = '';

  // Store frequency and voltage options from API
  public defaultFrequency: number = 0;
  public frequencyOptions: number[] = [];
  public defaultVoltage: number = 0;
  public voltageOptions: number[] = [];

  private displaySteps = [...DISPLAY_TIMEOUT_STEPS];
  private statsSteps = [...STATS_FREQUENCY_STEPS];
  public thermalPolicy = '';
  public minMv = 700;
  public maxMv = 1500;
  private reload$ = new Subject<void>();
  private destroy$ = new Subject<void>();

  public displays = ["NONE", "SSD1306 (128x32)", "SSD1309 (128x64)", "SH1107 (64x128)", "SH1107 (128x128)"];
  public rotations = [0, 90, 180, 270];
  public displayTimeoutControl: FormControl;
  public statsFrequencyControl: FormControl;

  constructor(
    private fb: FormBuilder,
    private systemService: SystemApiService,
    private toastr: ToastrService,
    private loadingService: LoadingService,
    private route: ActivatedRoute,
    private router: Router,
  ) {
    this.displayTimeoutControl = new FormControl();
    this.displayTimeoutControl.valueChanges.pipe(pairwise()).subscribe(([prev, next]) => {
      if (prev === next) {
        return;
      }

      this.form.patchValue({ displayTimeout: this.displaySteps[next] });
      this.form.controls['displayTimeout'].markAsDirty();
    });

    this.statsFrequencyControl = new FormControl();
    this.statsFrequencyControl.valueChanges.pipe(pairwise()).subscribe(([prev, next]) => {
      if (prev === next) {
        return;
      }

      this.form.patchValue({ statsFrequency: this.statsSteps[next] });
      this.form.controls['statsFrequency'].markAsDirty();
    });
  }

  ngOnInit(): void {
    this.loadDeviceSettings();
  }

  ngOnChanges(changes: SimpleChanges): void {
    // When URI changes, reload the device settings
    if (changes['uri'] && !changes['uri'].firstChange) {
      this.loadDeviceSettings();
    }
  }

  private loadDeviceSettings(): void {
    this.reload$.next();
    this.displaySteps = [...DISPLAY_TIMEOUT_STEPS];
    this.statsSteps = [...STATS_FREQUENCY_STEPS];
    this.formSubject.next(null);
    this.savedChanges = false;
    this.settingsUnlocked = false;
    const deviceUri = this.uri || '';


    // Fetch both system info and ASIC settings in parallel
    forkJoin({
      info: this.systemService.getInfo(deviceUri),
      asic: this.systemService.getAsicSettings(deviceUri)
    })
    .pipe(
      this.loadingService.lockUIUntilComplete(),
      takeUntil(this.reload$), takeUntil(this.destroy$)
    )
    .subscribe(({ info, asic }) => {
      // Store the frequency and voltage options from the API
      this.defaultFrequency = asic.defaultFrequency;
      this.frequencyOptions = asic.frequencyOptions;
      this.defaultVoltage = asic.defaultVoltage;
      this.voltageOptions = asic.voltageOptions;

      this.settingsUnlocked = info.overclockEnabled === 1 || (!deviceUri && this.route.snapshot.queryParamMap.has('oc'));
      this.thermalPolicy = info.asicFanFull && info.asicShutdown
        ? `Full fan at ${info.asicFanFull} °C, shutdown at ${info.asicShutdown} °C. These limits also apply in manual mode.`
        : '';
      this.minMv = asic.minCoreVoltage ?? 700;
      this.maxMv = asic.maxCoreVoltage ?? 1500;

        this.form = this.fb.group({
          display: [info.display, [Validators.required]],
          rotation: [info.rotation, [Validators.required]],
          invertscreen: [info.invertscreen == 1],
          displayTimeout: [info.displayTimeout, [
            Validators.required,
            Validators.min(-1),
            Validators.max(this.displayTimeoutMaxValue)
          ]],
          coreVoltage: [info.coreVoltage, [Validators.required, Validators.min(this.minMv), Validators.max(this.maxMv), Validators.pattern(/^\d+$/)]],
          frequency: [info.frequency, [Validators.required, Validators.min(100), Validators.max(800)]],
          autofanspeed: [info.autofanspeed == 1, [Validators.required]],
          minFanSpeed: [info.minFanSpeed, [Validators.required]],
          manualFanSpeed: [info.manualFanSpeed, [Validators.required]],
          temptarget: [info.temptarget, [Validators.required]],
          overheat_mode: [info.overheat_mode, [Validators.required]],
          statsFrequency: [info.statsFrequency, [
            Validators.required,
            Validators.min(0),
            Validators.max(this.statsFrequencyMaxValue)
          ]]
        });

        this.formSubject.next(this.form);

      this.form.controls['autofanspeed'].valueChanges.pipe(
        startWith(this.form.controls['autofanspeed'].value),
        takeUntil(this.reload$), takeUntil(this.destroy$)
      ).subscribe(autofanspeed => {
        if (autofanspeed) {
          this.form.controls['manualFanSpeed'].disable();
          this.form.controls['temptarget'].enable();
        } else {
          this.form.controls['manualFanSpeed'].enable();
          this.form.controls['temptarget'].disable();
        }
      });

      // Add custom value to predefined steps
      if (this.displaySteps.filter(x => x === info.displayTimeout).length === 0) {
        this.displaySteps.push(info.displayTimeout);
        this.displaySteps.sort((a, b) => a - b);
        this.displaySteps.push(this.displaySteps.shift() as number);
      }

      this.displayTimeoutControl.setValue(
        this.displaySteps.findIndex(x => x === info.displayTimeout)
      );

      // Add custom value to predefined steps
      if (this.statsSteps.filter(x => x === info.statsFrequency).length === 0) {
        this.statsSteps.push(info.statsFrequency);
        this.statsSteps.sort((a, b) => a - b);
      }

      this.statsFrequencyControl.setValue(
        this.statsSteps.findIndex(x => x === info.statsFrequency)
      );
    });
  }

  ngOnDestroy(): void {
    this.destroy$.next();
    this.destroy$.complete();
  }

  public updateSystem() {
    if (!this.form || this.form.invalid) return;
    const form = this.form.getRawValue();
    delete form.overheat_mode;
    // A thermal recovery may have reduced these values since the form was loaded.
    if (!this.form.controls['frequency'].dirty) delete form.frequency;
    if (!this.form.controls['coreVoltage'].dirty) delete form.coreVoltage;
    if (this.settingsUnlocked && (form.frequency != null || form.coreVoltage != null)) {
      form.overclockEnabled = 1;
    }

    const deviceUri = this.uri || '';
    this.systemService.updateSystem(deviceUri, form)
      .pipe(this.loadingService.lockUIUntilComplete(), takeUntil(this.reload$), takeUntil(this.destroy$))
      .subscribe({
        next: () => {
          const successMessage = this.uri ? `Saved settings for ${this.uri}` : 'Saved settings';
          if (this.isRestartRequired) {
            this.toastr.warning('You must restart this device after saving for changes to take effect.');
          }
          this.toastr.success(successMessage);
          this.form.markAsPristine();
          this.savedChanges = true;
        },
        error: (err: HttpErrorResponse) => {
          const errorMessage = this.uri ? `Could not save settings for ${this.uri}. ${err.message}` : `Could not save settings. ${err.message}`;
          this.toastr.error(errorMessage);
          this.savedChanges = false;
        }
      });
  }

  disableOverheatMode() {
    this.systemService.updateSystem(this.uri, { overheat_mode: 0 })
      .pipe(this.loadingService.lockUIUntilComplete(), takeUntil(this.reload$), takeUntil(this.destroy$))
      .subscribe({
        next: () => this.form.patchValue({ overheat_mode: 0 }),
        error: () => this.toastr.error('Could not clear overheat mode. Check cooling.')
      });
  }

  toggleOverclockMode(enable: boolean) {
    if (enable) {
      this.settingsUnlocked = true;
      return;
    }
    const defaults = { frequency: this.defaultFrequency, coreVoltage: this.defaultVoltage };
    this.systemService.updateSystem(this.uri, { overclockEnabled: 0, ...defaults })
      .pipe(this.loadingService.lockUIUntilComplete(), takeUntil(this.reload$), takeUntil(this.destroy$))
      .subscribe({
        next: () => {
          this.form.patchValue(defaults);
          this.form.controls['frequency'].markAsPristine();
          this.form.controls['coreVoltage'].markAsPristine();
          this.settingsUnlocked = false;
          if (!this.uri && this.route.snapshot.queryParamMap.has('oc')) {
            void this.router.navigate([], { relativeTo: this.route, queryParams: { oc: null },
              queryParamsHandling: 'merge', replaceUrl: true });
          }
          this.toastr.success('Default frequency and voltage restored.');
        },
        error: () => this.toastr.error('Could not restore default frequency and voltage.')
      });
  }

  public restart() {
    this.systemService.restart(this.uri)
      .pipe(this.loadingService.lockUIUntilComplete(), takeUntil(this.reload$), takeUntil(this.destroy$))
      .subscribe({
        next: () => {
          const successMessage = this.uri ? `Device at ${this.uri} restarted` : 'Device restarted';
          this.toastr.success(successMessage);
        },
        error: (err: HttpErrorResponse) => {
          const errorMessage = this.uri ? `Failed to restart device at ${this.uri}. ${err.message}` : `Failed to restart device. ${err.message}`;
          this.toastr.error(errorMessage);
        }
      });
  }

  get dropdownFrequency(): Dropdown {
    return this.buildDropdown('frequency', this.frequencyOptions, this.defaultFrequency);
  }

  get dropdownVoltage(): Dropdown {
    return this.buildDropdown('coreVoltage', this.voltageOptions, this.defaultVoltage);
  }

  get displayTimeoutMaxSteps(): number {
    return this.displaySteps.length - 1;
  }

  get displayTimeoutMaxValue(): number {
    return this.displaySteps[this.displayTimeoutMaxSteps - 1];
  }

  get statsFrequencyMaxSteps(): number {
    return this.statsSteps.length - 1;
  }

  get statsFrequencyMaxValue(): number {
    return this.statsSteps[this.statsFrequencyMaxSteps];
  }

  buildDropdown(formField: string, apiOptions: number[], defaultValue: number): Dropdown {
    if (!apiOptions.length) {
      return [];
    }

    // Convert options from API to dropdown format
    const options = apiOptions.map(option => {
      return {
        name: defaultValue === option ? `${option} (Default)` : `${option}`,
        value: option
      };
    });

    // Get current field value from form
    const currentValue = this.form?.get(formField)?.value;

    // If current field value exists and isn't in the options
    if (currentValue && !options.some(opt => opt.value === currentValue)) {
      options.push({
        name: `${currentValue} (Custom)`,
        value: currentValue
      });
      // Sort options by value
      options.sort((a, b) => a.value - b.value);
    }

    return options;
  }

  get noRestartFields(): string[] {
    return [
      'displayTimeout',
      'coreVoltage',
      'frequency',
      'autofanspeed',
      'manualFanSpeed',
      'minFanSpeed',
      'temptarget',
      'overheat_mode',
      'statsFrequency'
    ];
  }

  get isRestartRequired(): boolean {
    return !! Object.entries(this.form.controls)
      .filter(([field, control]) => control.dirty && !this.noRestartFields.includes(field)).length
  }
}
